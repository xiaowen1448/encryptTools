#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <archive.h>
#include <archive_entry.h>

#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

#include "core/AppPaths.h"
#include "core/PasswordImport.h"
#include "core/PasswordService.h"

namespace {

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

QByteArray readFile(const QString& path) {
  QFile file(path);
  require(file.open(QIODevice::ReadOnly), "cannot open test file");
  return file.readAll();
}

void writeFile(const QString& path, const QByteArray& data) {
  QFile file(path);
  require(file.open(QIODevice::WriteOnly), "cannot create test file");
  require(file.write(data) == data.size(), "cannot write test file");
}

void writeZip(const QString& path,
              const std::vector<std::pair<QString, QByteArray>>& entries) {
  archive* writer = archive_write_new();
  require(writer != nullptr, "cannot create ZIP writer");
  archive_write_add_filter_none(writer);
  archive_write_set_format_zip(writer);
  int status = ARCHIVE_OK;
#ifdef Q_OS_WIN
  status = archive_write_open_filename_w(
      writer, reinterpret_cast<const wchar_t*>(path.utf16()));
#else
  status = archive_write_open_filename(writer, path.toUtf8().constData());
#endif
  require(status == ARCHIVE_OK, "cannot open ZIP output");
  for (const auto& [name, data] : entries) {
    archive_entry* entry = archive_entry_new();
    require(entry != nullptr, "cannot create ZIP entry");
    const QByteArray nameBytes = name.toUtf8();
    archive_entry_set_pathname_utf8(entry, nameBytes.constData());
    archive_entry_set_size(entry, data.size());
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0600);
    status = archive_write_header(writer, entry);
    require(status == ARCHIVE_OK, "cannot write ZIP header");
    require(archive_write_data(writer, data.constData(), data.size()) ==
                static_cast<la_ssize_t>(data.size()),
            "cannot write ZIP data");
    archive_entry_free(entry);
  }
  require(archive_write_close(writer) == ARCHIVE_OK, "cannot close ZIP output");
  archive_write_free(writer);
}

}  // namespace

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  try {
    QTemporaryDir temporary(QDir::tempPath() + "/密码导入测试-XXXXXX");
    require(temporary.isValid(), "cannot create temporary directory");
    const QString root = temporary.path();
    const QString destination = root + "/pwd";
    require(QDir().mkpath(destination), "cannot create destination");

    const QString first = root + "/第一个.pwd";
    const QString second = root + "/second.pwd";
    PasswordService::save("first-test-password", first);
    PasswordService::save("second-test-password", second);
    const QByteArray firstData = readFile(first);
    const QByteArray secondData = readFile(second);
    const QString invalid = root + "/invalid.pwd";
    writeFile(invalid, "not a password file");

    auto direct = PasswordImport::prepare(
        {first, second, invalid, root + "/missing.pwd"}, destination);
    require(direct.candidates.size() == 2, "direct PWD import count mismatch");
    require(direct.failures.size() == 2, "direct PWD failure count mismatch");

    const QString zip = root + "/中文密码包.ZIP";
    const std::vector<std::pair<QString, QByteArray>> entries = {
        {QStringLiteral("子目录/密码.pwd"), firstData},
        {QStringLiteral("__MACOSX/._密码.pwd"), readFile(invalid)},
        {QStringLiteral("说明.txt"), QByteArray("not a password file")}};
    writeZip(zip, entries);
    auto archived = PasswordImport::prepare({zip}, destination);
    require(archived.candidates.size() == 1, "ZIP import count mismatch");
    require(archived.candidates.first().name == "密码.pwd", "ZIP filename mismatch");
    require(archived.failures.size() == 1, "ZIP failure count mismatch");

    const QString duplicates = root + "/duplicates.zip";
    const std::vector<std::pair<QString, QByteArray>> duplicateEntries = {
        {QStringLiteral("a/same.pwd"), firstData},
        {QStringLiteral("b/same.pwd"), secondData}};
    writeZip(duplicates, duplicateEntries);
    auto renamed = PasswordImport::prepare({duplicates}, destination);
    require(renamed.candidates.size() == 2, "duplicate ZIP import count mismatch");
    require(renamed.candidates[0].name == "same.pwd", "duplicate first name mismatch");
    require(renamed.candidates[1].name == "same_1.pwd", "duplicate second name mismatch");

    const QString corrupt = root + "/corrupt.zip";
    writeFile(corrupt, "not a ZIP archive");
    auto broken = PasswordImport::prepare({corrupt}, destination);
    require(broken.candidates.isEmpty(), "corrupt ZIP produced candidates");
    require(broken.failures.size() == 1, "corrupt ZIP failure count mismatch");

    writeFile(destination + "/same.pwd", firstData);
    auto overwrite = PasswordImport::prepare({duplicates}, destination);
    require(overwrite.overwriteCount == 1, "overwrite count mismatch");

    const QString portableInstall = root + "/portable";
    const QString portableData = root + "/portable-data";
    require(QDir().mkpath(portableInstall), "cannot create portable directory");
    require(AppPaths::passwordDirectoryFor(portableInstall, portableData) ==
                portableInstall + "/pwd",
            "writable installation must use local password directory");

    const QString readOnlyInstall = root + "/read-only";
    const QString readOnlyData = root + "/read-only-data";
    require(QDir().mkpath(readOnlyInstall), "cannot create read-only directory");
    require(QFile::setPermissions(readOnlyInstall, QFileDevice::ReadOwner |
                                                        QFileDevice::ExeOwner),
            "cannot make installation read-only");
    if (!QFileInfo(readOnlyInstall).isWritable()) {
      const QString fallback = AppPaths::passwordDirectoryFor(readOnlyInstall, readOnlyData);
      require(fallback == readOnlyData + "/password", "read-only fallback path mismatch");
      require(QDir(fallback).exists(), "fallback password directory was not created");
      const QString fallbackFile = fallback + "/fallback.pwd";
      PasswordService::save("fallback-test-password", fallbackFile);
      require(PasswordService::load(fallbackFile) == "fallback-test-password",
              "fallback password directory is not writable");
    }
    require(QFile::setPermissions(readOnlyInstall, QFileDevice::ReadOwner |
                                                     QFileDevice::WriteOwner |
                                                     QFileDevice::ExeOwner),
            "cannot restore installation permissions");

    if (argc > 1) {
      auto supplied = PasswordImport::prepare({QString::fromLocal8Bit(argv[1])}, destination);
      require(supplied.candidates.size() == 5, "supplied ZIP valid candidate count mismatch");
      require(supplied.failures.isEmpty(), "supplied ZIP failure count mismatch");
    }

    std::cout << "password import tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
