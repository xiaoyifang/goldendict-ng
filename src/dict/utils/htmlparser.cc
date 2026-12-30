#include "htmlparser.hh"

#include <cstring>

#include <lexbor/html/html.h>
#include <lexbor/dom/interfaces/comment.h>
#include <lexbor/dom/interfaces/text.h>

namespace {

class HtmlDocument
{
public:
  explicit HtmlDocument( const QString & html ):
    document_( lxb_html_document_create() )
  {
    if ( document_ == nullptr ) {
      return;
    }
    const QByteArray utf8 = html.toUtf8();
    // An HTML5 parser always builds a tree, even for malformed input.
    lxb_html_document_parse( document_, (const lxb_char_t *)utf8.constData(), utf8.size() );
  }

  ~HtmlDocument()
  {
    if ( document_ != nullptr ) {
      lxb_html_document_destroy( document_ );
    }
  }

  HtmlDocument( const HtmlDocument & )             = delete;
  HtmlDocument & operator=( const HtmlDocument & ) = delete;

  lxb_dom_node_t * rootNode() const
  {
    if ( document_ == nullptr ) {
      return nullptr;
    }
    return lxb_dom_document_root( &document_->dom_document );
  }

private:
  lxb_html_document_t * document_;
};

void walkTextNodes( const lxb_dom_node_t * node, QStringList & out )
{
  for ( const lxb_dom_node_t * n = node; n != nullptr; n = n->next ) {
    if ( n->type == LXB_DOM_NODE_TYPE_TEXT ) {
      const lexbor_str_t & str = lxb_dom_interface_text( n )->char_data.data;
      out += QString::fromUtf8( (const char *)str.data, (int)str.length );
    }
    else if ( n->type == LXB_DOM_NODE_TYPE_COMMENT ) {
      // Under WHATWG HTML parsing rules a CDATA section becomes a "bogus
      // comment" whose data starts with "[CDATA[", while QDomDocument counted
      // CDATA as text. Recover the wrapped text to keep that behavior.
      const lexbor_str_t & str = lxb_dom_interface_comment( n )->char_data.data;
      if ( str.length >= 8 && memcmp( str.data, "[CDATA[", 7 ) == 0 ) {
        size_t len = str.length;
        if ( str.data[ len - 2 ] == ']' && str.data[ len - 1 ] == ']' ) {
          len -= 2;
        }
        out += QString::fromUtf8( (const char *)str.data + 7, (int)( len - 7 ) );
      }
    }
    else {
      walkTextNodes( n->first_child, out );
    }
  }
}

// MDX/MDD headers carry their attributes on the first real element
// (<Dictionary>, <Library_Data> or <html>), which the HTML parser wraps in
// synthesized <html>/<head>/<body> elements. Find the first element that has
// any attribute, in document order.
const lxb_dom_node_t * findElementWithAttributes( const lxb_dom_node_t * node )
{
  for ( const lxb_dom_node_t * n = node; n != nullptr; n = n->next ) {
    if ( n->type == LXB_DOM_NODE_TYPE_ELEMENT
         && lxb_dom_element_first_attribute( lxb_dom_interface_element( n ) ) != nullptr ) {
      return n;
    }
    if ( const lxb_dom_node_t * found = findElementWithAttributes( n->first_child ) ) {
      return found;
    }
  }
  return nullptr;
}

} // anonymous namespace

namespace HtmlParser {

QStringList collectTextNodes( const QString & html )
{
  QStringList result;
  const HtmlDocument doc( html );
  if ( doc.rootNode() != nullptr ) {
    walkTextNodes( doc.rootNode(), result );
  }
  return result;
}

QHash< QString, QString > rootAttributes( const QString & html )
{
  QHash< QString, QString > result;
  const HtmlDocument doc( html );
  const lxb_dom_node_t * root = doc.rootNode();
  if ( root == nullptr ) {
    return result;
  }

  const lxb_dom_node_t * elementNode = findElementWithAttributes( root );
  if ( elementNode == nullptr ) {
    return result;
  }

  for ( lxb_dom_attr_t * attr = lxb_dom_element_first_attribute( lxb_dom_interface_element( elementNode ) ); attr != nullptr;
        attr                  = lxb_dom_element_next_attribute( attr ) ) {
    size_t nameLen           = 0;
    size_t valueLen          = 0;
    const lxb_char_t * name  = lxb_dom_attr_qualified_name( attr, &nameLen );
    const lxb_char_t * value = lxb_dom_attr_value( attr, &valueLen );
    result.insert( QString::fromUtf8( (const char *)name, (int)nameLen ).toLower(),
                   QString::fromUtf8( (const char *)value, (int)valueLen ) );
  }
  return result;
}

} // namespace HtmlParser
