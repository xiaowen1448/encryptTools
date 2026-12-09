#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace PasswordImport {

struct Candidate {
  QString name;
  QByteArray data;
  QString source;
};

struct Failure {
  QString source;
  QString reason;
};

struct Result {
  QList<Candidate> candidates;
  QList<Failure> failures;
  int overwriteCount = 0;
};

Result prepare(const QStringList& paths, const QString& destinationDirectory);

}  // namespace PasswordImport
