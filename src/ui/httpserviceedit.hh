/* This file is part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#pragma once

#include "config.hh"

#include <QDialog>
#include <QSet>

class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QTableWidget;

/// Editor dialog for a single Config::HttpService entry: request templates,
/// headers and user parameters.
class HttpServiceEditor: public QDialog
{
  Q_OBJECT

public:

  HttpServiceEditor( QWidget * parent, const Config::HttpService & service );

  /// Returns the edited service. Only meaningful after the dialog has been
  /// accepted.
  Config::HttpService getService() const
  {
    return service;
  }

private:

  Config::HttpService service;

  QLineEdit * nameEdit;
  QComboBox * typeCombo;
  QComboBox * methodCombo;
  QLineEdit * urlEdit;
  QPlainTextEdit * bodyEdit;
  QTableWidget * headersTable;
  QTableWidget * paramsTable;

  /// False until every widget is constructed; guards signal handlers that
  /// run while the dialog is still being built.
  bool paramSyncEnabled = false;

  void fillTable( QTableWidget * table, const QList< QPair< QString, QString > > & rows );
  QList< QPair< QString, QString > > collectTable( QTableWidget * table ) const;

  /// Extracts the %P:key% placeholder names from a template text.
  static QSet< QString > detectParamKeys( const QString & text );

private slots:

  /// Adds a row to the parameters table for every %P:key% placeholder found
  /// in the URL template, the body template and the header values. Rows the
  /// user already filled in (including unreferenced ones) are kept as-is.
  void syncDetectedParams();

  void addHeaderRow();
  void removeHeaderRow();
  void addParamRow();
  void removeParamRow();
  void accept() override;
};
