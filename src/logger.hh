#pragma once

#include <QString>

/// Manage Logging, mainly for switching to log-to-file because of Windows
namespace Logger {
void switchLoggingMethod( bool logToFile );
void closeLogFile();
/// Returns the expected log file path (may or may not exist on disk)
QString getLogFilePath();
}; // namespace Logger
