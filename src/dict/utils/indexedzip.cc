/* This file is (c) 2008-2012 Konstantin Isakov <ikm@goldendict.org>
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#include "indexedzip.hh"
#include "zipfile.hh"
#include <zlib.h>
#include "text.hh"
#include "iconv.hh"
#include <QMutexLocker>
#include <set>

using namespace BtreeIndexing;
using std::vector;

bool IndexedZip::openZipFile( const QString & name )
{
  zip.setFileName( name );

  zipIsOpen = zip.open( QFile::ReadOnly );

  return zipIsOpen;
}

bool IndexedZip::hasFile( const std::u32string & name )
{
  if ( !zipIsOpen ) {
    return false;
  }

  vector< WordArticleLink > links = findArticles( name );

  return !links.empty();
}

bool IndexedZip::loadFile( const std::u32string & name, vector< char > & data )
{
  if ( !zipIsOpen ) {
    return false;
  }

  vector< WordArticleLink > links = findArticles( name );

  if ( links.empty() ) {
    return false;
  }

  return loadFile( links[ 0 ].articleOffset, data );
}

bool IndexedZip::loadFile( uint32_t offset, vector< char > & data )
{
  if ( !zipIsOpen ) {
    return false;
  }

  QMutexLocker _( &mutex );
  // Now seek into the zip file and read its header
  if ( !zip.seek( offset ) ) {
    return false;
  }

  //the offset is central dir header position.
  ZipFile::LocalFileHeader header;

  if ( !ZipFile::readLocalHeaderFromCentral( zip, header ) ) {
    vector< string > zipFileNames;
    zip.getFilenames( zipFileNames );
    qDebug() << "Failed to load header";
    string filename;
    if ( zip.getCurrentFile() < (int)zipFileNames.size() ) {
      filename = zipFileNames.at( zip.getCurrentFile() );
    }

    qDebug() << "Current failed zip file:" << QString::fromStdString( filename );

    // Dump the details of the failure: a signature mismatch at this position
    // means the index offset does not point at a central directory record
    // (stale index, Zip64 archive quirks or a corrupted archive).
    zip.seek( offset );
    const QByteArray preview = zip.read( 16 );
    qDebug() << "Header read failed: offset in index:" << offset << "| zip file size:" << zip.size()
             << "| expected signature: 0x02014b50"
             << "| actual first 16 bytes:" << QString::fromLatin1( preview.toHex( ' ' ) );
    return false;
  }

  zip.seek( header.offset );
  if ( !ZipFile::skipLocalHeader( zip ) ) {
    zip.seek( header.offset );
    const QByteArray preview = zip.read( 16 );
    qDebug() << "Failed to skip local header: local header offset:" << header.offset << "| zip file size:" << zip.size()
             << "| expected signature: 0x04034b50"
             << "| actual first 16 bytes:" << QString::fromLatin1( preview.toHex( ' ' ) );
    return false;
  }

  // Which algorithm was used?
  switch ( header.compressionMethod ) {
    case ZipFile::Uncompressed:
      qDebug() << "Uncompressed";
      data.resize( header.uncompressedSize );
      return (size_t)zip.read( &data.front(), data.size() ) == data.size();

    case ZipFile::Deflated: {
      // Decompress the data using the zlib library
      // Check for unusually large compressed size,100MB
      if ( header.compressedSize > 100000000 ) { // Example threshold
        qDebug() << "Unusually large compressed size:" << header.compressedSize;
        return false;
      }
      if ( header.compressedSize == 0 ) {
        //the compress data should have some issue.
        qDebug() << "compressed size is 0;";
        return false;
      }
      QByteArray compressedData = zip.read( header.compressedSize );

      if ( compressedData.size() != (int)header.compressedSize ) {
        return false;
      }

      data.resize( header.uncompressedSize );

      z_stream stream = {};

      stream.next_in   = (Bytef *)compressedData.data();
      stream.avail_in  = compressedData.size();
      stream.next_out  = (Bytef *)&data.front();
      stream.avail_out = data.size();

      if ( inflateInit2( &stream, -MAX_WBITS ) != Z_OK ) {
        data.clear();
        return false;
      }

      int ret = inflate( &stream, Z_FINISH );
      if ( ret != Z_STREAM_END ) {
        qDebug() << "Not zstream end! Stream total_in:" << stream.total_in << "total_out:" << stream.total_out
                 << "msg:" << ( stream.msg ? stream.msg : "none" );

        data.clear();

        int endRet = inflateEnd( &stream );
        if ( endRet != Z_OK ) {
          qDebug() << "inflateEnd failed after inflate! msg:" << ( stream.msg ? stream.msg : "none" );
        }

        return false;
      }

      ret = inflateEnd( &stream );
      if ( ret != Z_OK ) {
        qDebug() << "inflateEnd failed! msg:" << ( stream.msg ? stream.msg : "none" );

        data.clear();

        return false;
      }

      return true;
    }

    default:

      return false;
  }
}

bool IndexedZip::indexFile( BtreeIndexing::IndexedWords & zipFileNames, quint32 * filesCount )
{
  if ( !zipIsOpen ) {
    return false;
  }

  QMutexLocker _( &mutex );
  if ( !ZipFile::positionAtCentralDir( zip ) ) {
    return false;
  }

  // File seems to be a valid zip file
  ZipFile::CentralDirEntry entry;

  if ( filesCount ) {
    *filesCount = 0;
  }

  struct Entry
  {
    QByteArray name;
    uint32_t offset;
    bool declaredInUtf8;
    std::u32string utf8Name;            // strict UTF-8 reading, empty if the bytes aren't valid UTF-8
    std::set< std::u32string > aliases; // legacy code page / locale readings
  };
  std::vector< Entry > entries;

  while ( ZipFile::readNextEntry( zip, entry ) ) {
    if ( entry.compressionMethod == ZipFile::Unsupported ) {
      qWarning() << "Zip warning: compression method unsupported -- skipping file" << entry.fileName.data();
      continue;
    }
    entries.push_back( { entry.fileName, entry.centralHeaderOffset, entry.fileNameInUTF8 } );
  }

  /// Converts the raw name with the given encoding, accepting the result only
  /// when the whole byte sequence was consumed: Iconv::convert stops at the
  /// first invalid byte and returns the decoded prefix, which must not become
  /// an index key. libiconv's UTF-8 is also strict about overlong forms and
  /// surrogates, which Text::toUtf32 would accept.
  const auto decodeFully = []( const char * encoding, const QByteArray & bytes ) -> std::u32string {
    try {
      Iconv ic( encoding );
      const void * in = bytes.constData();
      size_t left     = bytes.size();
      QString out     = ic.convert( in, left );
      if ( left != 0 || out.isEmpty() ) {
        return {};
      }
      return out.toStdU32String();
    }
    catch ( Iconv::Ex & ) {
      return {};
    }
  };

  // Index the declared UTF-8 names first: loadFile() takes the first link of
  // a key's chain, so a real filename must always win over another entry's
  // speculative decoding alias, whatever the archive entry order is.
  for ( const Entry & e : entries ) {
    if ( e.declaredInUtf8 ) {
      zipFileNames.addSingleWord( Text::toUtf32( std::string( e.name.constData(), e.name.size() ) ), e.offset );
      if ( filesCount ) {
        *filesCount += 1;
      }
    }
  }

  // The archive does not declare the name's encoding, and most legacy code
  // pages (OEM, Windows ANSI) map every byte "validly", so a single candidate
  // can't be picked reliably. Index every plausible decoding instead; all keys
  // point at the same central-directory offset, so a lookup hits whichever
  // spelling the dictionary text happens to use.
  //
  // The priority between competing spellings must not depend on the archive
  // entry order either, so the candidates are computed per entry first and
  // then indexed in two separate passes: the strict UTF-8 reading of every
  // entry (many archivers write UTF-8 bytes without setting the flag) before
  // any legacy code-page or locale alias.

  static const char * const legacyEncodings[] = { "CP866", "CP1251", "IBM437" };

  for ( Entry & e : entries ) {
    if ( e.declaredInUtf8 ) {
      continue;
    }

    e.utf8Name = decodeFully( "UTF-8", e.name );

    for ( const char * encoding : legacyEncodings ) {
      if ( std::u32string decoded = decodeFully( encoding, e.name ); !decoded.empty() && decoded != e.utf8Name ) {
        e.aliases.insert( decoded );
      }
    }

    // The system locale's 8-bit encoding (e.g. CP1251 on a Russian Windows).
    QString localName = QString::fromLocal8Bit( e.name.constData(), e.name.size() );
    if ( !localName.isEmpty() && !localName.contains( QChar( 0xFFFD ) ) ) {
      std::u32string decoded = localName.toStdU32String();
      if ( decoded != e.utf8Name ) {
        e.aliases.insert( decoded );
      }
    }
  }

  for ( const Entry & e : entries ) {
    if ( !e.declaredInUtf8 && !e.utf8Name.empty() ) {
      zipFileNames.addSingleWord( e.utf8Name, e.offset );
    }
  }

  for ( const Entry & e : entries ) {
    if ( e.declaredInUtf8 ) {
      continue;
    }

    if ( e.utf8Name.empty() && e.aliases.empty() ) {
      qWarning() << "Zip warning: failed to decode file name -- skipping file" << e.name.data();
      continue;
    }

    for ( const std::u32string & name : e.aliases ) {
      zipFileNames.addSingleWord( name, e.offset );
    }
    // Count archive entries, not the duplicate keys generated for them.
    if ( filesCount ) {
      *filesCount += 1;
    }
  }
  return true;
}
