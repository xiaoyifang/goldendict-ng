/* This file is part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#pragma once

#include "config.hh"

#include <QDialog>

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

  void fillTable( QTableWidget * table, const QList< QPair< QString, QString > > & rows, bool valueIsSecret );
  QList< QPair< QString, QString > > collectTable( QTableWidget * table ) const;

private slots:

  void addHeaderRow();
  void removeHeaderRow();
  void addParamRow();
  void removeParamRow();
  void accept() override;
};
