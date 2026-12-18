/* This file is part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#include "httpserviceedit.hh"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

/// Masks secret values (API keys etc.) while editing.
class PasswordItemDelegate: public QStyledItemDelegate
{
public:
  using QStyledItemDelegate::QStyledItemDelegate;

  QWidget * createEditor( QWidget * parent, const QStyleOptionViewItem &, const QModelIndex & ) const override
  {
    auto * edit = new QLineEdit( parent );
    edit->setEchoMode( QLineEdit::Password );
    return edit;
  }
};

} // namespace

HttpServiceEditor::HttpServiceEditor( QWidget * parent, const Config::HttpService & service_ ):
  QDialog( parent ),
  service( service_ )
{
  setWindowTitle( tr( "Edit HTTP Service" ) );
  setMinimumWidth( 560 );

  auto * mainLayout = new QVBoxLayout( this );

  auto * formLayout = new QFormLayout();
  nameEdit          = new QLineEdit( service.name );
  typeCombo         = new QComboBox();
  typeCombo->addItem( tr( "Html" ), (int)Config::HttpService::Html );
  typeCombo->addItem( tr( "Plain Text" ), (int)Config::HttpService::PlainText );
  typeCombo->addItem( tr( "Audio" ), (int)Config::HttpService::Audio );
  typeCombo->setCurrentIndex( typeCombo->findData( (int)service.type ) );
  methodCombo = new QComboBox();
  methodCombo->addItem( "GET" );
  methodCombo->addItem( "POST" );
  methodCombo->setCurrentText( service.method );
  formLayout->addRow( tr( "Name:" ), nameEdit );
  formLayout->addRow( tr( "Type:" ), typeCombo );
  formLayout->addRow( tr( "Method:" ), methodCombo );
  mainLayout->addLayout( formLayout );

  urlEdit = new QLineEdit( service.urlTemplate );
  urlEdit->setPlaceholderText( QString::fromUtf8( "https://example.com/api?q=%GDWORD%" ) );
  mainLayout->addWidget( new QLabel( tr( "URL template:" ), this ) );
  mainLayout->addWidget( urlEdit );

  mainLayout->addWidget( new QLabel( tr( "Request body template (POST only):" ), this ) );
  bodyEdit = new QPlainTextEdit( service.bodyTemplate );
  bodyEdit->setPlaceholderText( QString::fromUtf8( "<speak><voice name='%P:voice%'>%GDWORD%</voice></speak>" ) );
  mainLayout->addWidget( bodyEdit );

  mainLayout->addWidget( new QLabel( tr( "Headers:" ), this ) );
  headersTable = new QTableWidget( 0, 2, this );
  headersTable->setHorizontalHeaderLabels( { tr( "Name" ), tr( "Value" ) } );
  headersTable->horizontalHeader()->setSectionResizeMode( QHeaderView::Stretch );
  fillTable( headersTable, service.headers, false );
  auto * headerButtons = new QHBoxLayout();
  auto * addHeader     = new QPushButton( tr( "Add" ), this );
  auto * delHeader     = new QPushButton( tr( "Remove" ), this );
  connect( addHeader, &QPushButton::clicked, this, &HttpServiceEditor::addHeaderRow );
  connect( delHeader, &QPushButton::clicked, this, &HttpServiceEditor::removeHeaderRow );
  headerButtons->addWidget( addHeader );
  headerButtons->addWidget( delHeader );
  headerButtons->addStretch( 1 );
  mainLayout->addWidget( headersTable );
  mainLayout->addLayout( headerButtons );

  mainLayout->addWidget( new QLabel( tr( "Parameters (referenced as %P:key% in templates):" ), this ) );
  paramsTable = new QTableWidget( 0, 2, this );
  paramsTable->setHorizontalHeaderLabels( { tr( "Name" ), tr( "Value" ) } );
  paramsTable->horizontalHeader()->setSectionResizeMode( QHeaderView::Stretch );
  fillTable( paramsTable, service.params, true );
  paramsTable->setItemDelegateForColumn( 1, new PasswordItemDelegate( paramsTable ) );
  auto * paramButtons = new QHBoxLayout();
  auto * addParam     = new QPushButton( tr( "Add" ), this );
  auto * delParam     = new QPushButton( tr( "Remove" ), this );
  connect( addParam, &QPushButton::clicked, this, &HttpServiceEditor::addParamRow );
  connect( delParam, &QPushButton::clicked, this, &HttpServiceEditor::removeParamRow );
  paramButtons->addWidget( addParam );
  paramButtons->addWidget( delParam );
  paramButtons->addStretch( 1 );
  mainLayout->addWidget( paramsTable );
  mainLayout->addLayout( paramButtons );

  auto * buttons = new QDialogButtonBox( QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this );
  connect( buttons, &QDialogButtonBox::accepted, this, &HttpServiceEditor::accept );
  connect( buttons, &QDialogButtonBox::rejected, this, &QDialog::reject );
  mainLayout->addWidget( buttons );
}

void HttpServiceEditor::fillTable( QTableWidget * table,
                                   const QList< QPair< QString, QString > > & rows,
                                   bool valueIsSecret )
{
  table->setRowCount( rows.size() );
  for ( int i = 0; i < rows.size(); ++i ) {
    table->setItem( i, 0, new QTableWidgetItem( rows[ i ].first ) );
    table->setItem( i, 1, new QTableWidgetItem( rows[ i ].second ) );
    if ( valueIsSecret && !rows[ i ].second.isEmpty() ) {
      QTableWidgetItem * item = table->item( i, 1 );
      // QTableWidget has no per-item echo mode; mark secret values visually
      // instead of masking them.
      item->setToolTip( tr( "Secret values (API keys etc.) are stored in plain text in the configuration file." ) );
    }
  }
}

QList< QPair< QString, QString > > HttpServiceEditor::collectTable( QTableWidget * table ) const
{
  QList< QPair< QString, QString > > rows;
  for ( int i = 0; i < table->rowCount(); ++i ) {
    QString k, v;
    if ( table->item( i, 0 ) ) {
      k = table->item( i, 0 )->text().trimmed();
    }
    if ( table->item( i, 1 ) ) {
      v = table->item( i, 1 )->text();
    }
    if ( !k.isEmpty() ) {
      rows.push_back( qMakePair( k, v ) );
    }
  }
  return rows;
}

void HttpServiceEditor::addHeaderRow()
{
  headersTable->setRowCount( headersTable->rowCount() + 1 );
  headersTable->setItem( headersTable->rowCount() - 1, 0, new QTableWidgetItem() );
  headersTable->setItem( headersTable->rowCount() - 1, 1, new QTableWidgetItem() );
}

void HttpServiceEditor::removeHeaderRow()
{
  int row = headersTable->currentRow();
  if ( row >= 0 ) {
    headersTable->removeRow( row );
  }
}

void HttpServiceEditor::addParamRow()
{
  paramsTable->setRowCount( paramsTable->rowCount() + 1 );
  paramsTable->setItem( paramsTable->rowCount() - 1, 0, new QTableWidgetItem() );
  paramsTable->setItem( paramsTable->rowCount() - 1, 1, new QTableWidgetItem() );
}

void HttpServiceEditor::removeParamRow()
{
  int row = paramsTable->currentRow();
  if ( row >= 0 ) {
    paramsTable->removeRow( row );
  }
}

void HttpServiceEditor::accept()
{
  if ( nameEdit->text().trimmed().isEmpty() ) {
    QMessageBox::critical( this, tr( "Error" ), tr( "The service name is empty." ) );
    return;
  }

  if ( urlEdit->text().trimmed().isEmpty() ) {
    QMessageBox::critical( this, tr( "Error" ), tr( "The URL template is empty." ) );
    return;
  }

  service.name         = nameEdit->text().trimmed();
  service.type         = (Config::HttpService::Type)( typeCombo->currentData().toInt() );
  service.method       = methodCombo->currentText();
  service.urlTemplate  = urlEdit->text().trimmed();
  service.bodyTemplate = bodyEdit->toPlainText();
  service.headers      = collectTable( headersTable );
  service.params       = collectTable( paramsTable );

  QDialog::accept();
}
