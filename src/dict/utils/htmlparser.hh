#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

// Minimal HTML5 parsing helpers built on lexbor (https://lexbor.com),
// a WHATWG HTML5 spec-compliant parser. Dictionary formats (StarDict 'k',
// MDX headers) contain real-world HTML, which must not be parsed as strict XML.

namespace HtmlParser {

// Extract the content of every text node of the document, in document order.
// Adjacent text is merged like a browser would do.
QStringList collectTextNodes( const QString & html );

// Return the attributes of the first element that carries any, in document
// order. MDX/MDD headers put them on <Dictionary>/<Library_Data>/<html>,
// which the HTML parser may wrap in synthesized elements.
// Attribute names are lowercased, as the HTML5 spec requires; values are kept verbatim.
QHash< QString, QString > rootAttributes( const QString & html );

} // namespace HtmlParser
