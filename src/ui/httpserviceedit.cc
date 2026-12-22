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
#include <QRegularExpression>
#include <QTableWidget>
#include <QVBoxLayout>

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
  fillTable( headersTable, service.headers );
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

  mainLayout->addWidget(
    new QLabel( tr( "Parameters (auto-detected from %P:key% placeholders in the templates):" ), this ) );
  paramsTable = new QTableWidget( 0, 2, this );
  paramsTable->setHorizontalHeaderLabels( { tr( "Name" ), tr( "Value" ) } );
  paramsTable->horizontalHeader()->setSectionResizeMode( QHeaderView::Stretch );
  fillTable( paramsTable, service.params );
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

  // Auto-detect %P:key% parameters as the templates are edited.
  paramSyncEnabled = true;
  connect( urlEdit, &QLineEdit::textChanged, this, &HttpServiceEditor::syncDetectedParams );
  connect( bodyEdit, &QPlainTextEdit::textChanged, this, &HttpServiceEditor::syncDetectedParams );
  connect( headersTable, &QTableWidget::itemChanged, this, &HttpServiceEditor::syncDetectedParams );
  syncDetectedParams();
}

void HttpServiceEditor::fillTable( QTableWidget * table, const QList< QPair< QString, QString > > & rows )
{
  table->setRowCount( rows.size() );
  for ( int i = 0; i < rows.size(); ++i ) {
    table->setItem( i, 0, new QTableWidgetItem( rows[ i ].first ) );
    table->setItem( i, 1, new QTableWidgetItem( rows[ i ].second ) );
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

QSet< QString > HttpServiceEditor::detectParamKeys( const QString & text )
{
  static const QRegularExpression paramRx( QStringLiteral( "%P:([^%]+)%" ) );

  QSet< QString > keys;
  auto it = paramRx.globalMatch( text );
  while ( it.hasNext() ) {
    // Trimmed to match what collectTable() saves, so a template like
    // "%P: token %" does not create a duplicate row on every edit.
    keys.insert( it.next().captured( 1 ).trimmed() );
  }
  return keys;
}

void HttpServiceEditor::syncDetectedParams()
{
  if ( !paramSyncEnabled ) {
    return;
  }

  QSet< QString > keys = detectParamKeys( urlEdit->text() );
  keys.unite( detectParamKeys( bodyEdit->toPlainText() ) );
  for ( int i = 0; i < headersTable->rowCount(); ++i ) {
    if ( headersTable->item( i, 1 ) ) {
      keys.unite( detectParamKeys( headersTable->item( i, 1 )->text() ) );
    }
  }

  // Collect the parameter names already present; only append the missing
  // ones so existing values (and manually added rows) are preserved.
  QSet< QString > existing;
  for ( int i = 0; i < paramsTable->rowCount(); ++i ) {
    if ( paramsTable->item( i, 0 ) ) {
      const QString name = paramsTable->item( i, 0 )->text().trimmed();
      if ( !name.isEmpty() ) {
        existing.insert( name );
      }
    }
  }

  for ( const QString & key : keys ) {
    if ( !key.isEmpty() && !existing.contains( key ) ) {
      int row = paramsTable->rowCount();
      paramsTable->setRowCount( row + 1 );
      paramsTable->setItem( row, 0, new QTableWidgetItem( key ) );
      paramsTable->setItem( row, 1, new QTableWidgetItem() );
    }
  }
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

  if ( QUrl( service.urlTemplate ).scheme() == QLatin1String( "http" ) ) {
    const auto ret = QMessageBox::warning( this,
                                           tr( "Insecure URL" ),
                                           tr( "The URL template uses plain HTTP. Credentials and lookup text "
                                               "will be sent unencrypted. Continue anyway?" ),
                                           QMessageBox::Yes | QMessageBox::No,
                                           QMessageBox::No );
    if ( ret != QMessageBox::Yes ) {
      return;
    }
  }

  QDialog::accept();
}
