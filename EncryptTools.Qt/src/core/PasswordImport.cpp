#include "PasswordImport.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <archive.h>
#include <archive_entry.h>

#include "PasswordService.h"

namespace PasswordImport {
namespace {

constexpr qint64 MaxEntrySize = 16 * 1024 * 1024;

QString archiveError(archive* reader) {
  const char* error = archive_error_string(reader);
  return error ? QString::fromUtf8(error) : QStringLiteral("压缩包读取失败");
}

bool openArchive(archive* reader, const QString& path) {
#ifdef Q_OS_WIN
  return archive_read_open_filename_w(
             reader, reinterpret_cast<const wchar_t*>(path.utf16()), 10240) == ARCHIVE_OK;
#else
  return archive_read_open_filename(reader, path.toUtf8().constData(), 10240) == ARCHIVE_OK;
#endif
}

QString entryName(archive_entry* entry) {
  const char* rawPath = archive_entry_pathname_utf8(entry);
  if (!rawPath) rawPath = archive_entry_pathname(entry);
  if (!rawPath) return {};
  QString path = QString::fromUtf8(rawPath);
  path.replace('\\', '/');
  const QStringList parts = path.split('/', Qt::SkipEmptyParts);
  if (parts.contains("__MACOSX")) return {};
  const QString name = QFileInfo(path).fileName();
  if (name.isEmpty() || name == "." || name == ".." || name.startsWith("._")) return {};
  return name;
}

bool readZip(const QString& path, QList<Candidate>& candidates, QList<Failure>& failures) {
  archive* reader = archive_read_new();
  if (!reader) {
    failures.append({path, QStringLiteral("无法创建压缩包读取器")});
    return false;
  }
  archive_read_support_filter_all(reader);
  archive_read_support_format_zip(reader);
  if (!openArchive(reader, path)) {
    failures.append({path, archiveError(reader)});
    archive_read_free(reader);
    return false;
  }

  bool ok = true;
  archive_entry* entry = nullptr;
  int status = ARCHIVE_OK;
  while ((status = archive_read_next_header(reader, &entry)) == ARCHIVE_OK) {
    if (archive_entry_filetype(entry) != AE_IFREG) {
      archive_read_data_skip(reader);
      continue;
    }
    const QString name = entryName(entry);
    if (name.isEmpty()) {
      archive_read_data_skip(reader);
      continue;
    }
    if (archive_entry_size(entry) > MaxEntrySize) {
      failures.append({path + "::" + name, QStringLiteral("密码文件超过允许的大小")});
      ok = false;
      break;
    }
    QByteArray data;
    char buffer[8192];
    la_ssize_t count = 0;
    while ((count = archive_read_data(reader, buffer, sizeof(buffer))) > 0) {
      if (data.size() + count > MaxEntrySize) {
        failures.append({path + "::" + name, QStringLiteral("密码文件超过允许的大小")});
        ok = false;
        break;
      }
      data.append(buffer, static_cast<int>(count));
    }
    if (!ok) break;
    if (count < 0) {
      failures.append({path + "::" + name, archiveError(reader)});
      ok = false;
      break;
    }
    candidates.append({name, data, path + "::" + name});
  }
  if (status != ARCHIVE_EOF) {
    failures.append({path, archiveError(reader)});
    ok = false;
  }
  archive_read_free(reader);
  return ok;
}

}  // namespace

Result prepare(const QStringList& paths, const QString& destinationDirectory) {
  Result result;
  QList<Candidate> candidates;
  for (const QString& source : paths) {
    const QFileInfo info(source);
    if (!info.exists() || !info.isFile()) {
      result.failures.append({source, QStringLiteral("文件不存在或不是普通文件")});
      continue;
    }
    if (info.suffix().compare("zip", Qt::CaseInsensitive) == 0) {
      const int before = candidates.size();
      if (!readZip(source, candidates, result.failures)) {
        while (candidates.size() > before) candidates.removeLast();
      }
      continue;
    }
    QFile file(source);
    if (!file.open(QIODevice::ReadOnly)) {
      result.failures.append({source, file.errorString()});
      continue;
    }
    const QByteArray data = file.readAll();
    if (file.error() != QFileDevice::NoError) {
      result.failures.append({source, file.errorString()});
      continue;
    }
    if (data.size() > MaxEntrySize) {
      result.failures.append({source, QStringLiteral("密码文件超过允许的大小")});
      continue;
    }
    candidates.append({info.fileName(), data, source});
  }

  QSet<QString> usedNames;
  for (const Candidate& candidate : candidates) {
    if (PasswordService::validate(candidate.data))
      result.candidates.append(candidate);
    else
      result.failures.append({candidate.source, QStringLiteral("密码文件格式或内容校验失败")});
  }
  for (Candidate& candidate : result.candidates) {
    const QFileInfo info(candidate.name);
    const QString base = info.completeBaseName();
    const QString suffix = info.suffix().isEmpty() ? QString() : "." + info.suffix();
    QString name = candidate.name;
    int index = 1;
    while (usedNames.contains(name.toCaseFolded()))
      name = QString("%1_%2%3").arg(base).arg(index++).arg(suffix);
    usedNames.insert(name.toCaseFolded());
    candidate.name = name;
    if (QFileInfo::exists(QDir(destinationDirectory).filePath(name))) ++result.overwriteCount;
  }
  return result;
}

}  // namespace PasswordImport
