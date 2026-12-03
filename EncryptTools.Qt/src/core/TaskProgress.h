#pragma once

#include <QtGlobal>
#include <QVector>

namespace EncryptTools {

class TaskEtaEstimator {
public:
  void addSample(qint64 bytes, qint64 durationMs, double cpuLoad = -1.0);

  qint64 remainingMs(qint64 remainingBytes, int remainingFiles,
                     qint64 currentRemainingBytes = 0, bool currentActive = false,
                     qint64 currentProcessedBytes = 0, qint64 currentElapsedMs = 0,
                     double currentCpuLoad = -1.0) const;

private:
  struct Sample {
    qint64 bytes = 0;
    qint64 durationMs = 0;
    double cpuLoad = -1.0;
  };

  QVector<Sample> samples_;
};

int combinedProgressPercent(int completedFiles, int totalFiles,
                            qint64 completedBytes, qint64 totalBytes);

}
