#pragma once

#include <QIcon>
#include <QPixmap>
#include <QString>
#include <QStringList>

#include <functional>

namespace FileWorkspaceUtils {

inline constexpr bool kPaginationEnabled = false;
inline constexpr int MixedEncryptionRole = Qt::UserRole + 2;

double systemCpuLoad();
QString sizeText(qint64 bytes);
QString completedTypeText(const QString& status, bool encrypt);
QIcon fileTypeIcon(const QString& typeText);
QPixmap mixedEncryptionPixmap(int iconSize);
QIcon mixedEncryptionIcon();
bool hasEncryptionSuffix(const QString& path, const QString& suffix);
QStringList discover(const QStringList& roots, bool recursive,
                     const std::function<bool()>& cancel = {});
bool replaceFileAtomically(const QString& temporaryPath, const QString& destinationPath,
                           const std::function<bool()>& cancel = {});
bool filesIdentical(const QString& firstPath, const QString& secondPath);
bool removeFileAllowingReadOnly(const QString& path);
QString decryptedDestinationPath(const QString& source, const QString& suffix);
bool isTemporaryEncryptionFile(const QString& path);
QString outputPath(const QString& source, bool encrypt, bool inPlace,
                   const QString& suffix, bool randomName, bool secondaryEncrypt);

}
