#include "TaskProgress.h"

#include <QtMath>

#include <algorithm>
#include <cmath>
#include <limits>

namespace EncryptTools {

namespace {

double sampleWeight(int index, int sampleCount, double sampleCpuLoad,
                    double currentCpuLoad) {
  double weight = std::exp(-(sampleCount - 1 - index) / 8.0);
  if (currentCpuLoad >= 0.0 && sampleCpuLoad >= 0.0)
    weight *= std::exp(-std::abs(sampleCpuLoad - currentCpuLoad) / 0.35);
  return weight;
}

}

void TaskEtaEstimator::addSample(qint64 bytes, qint64 durationMs, double cpuLoad) {
  if (bytes < 0 || durationMs <= 0) return;
  samples_.append({bytes, durationMs, cpuLoad});
  while (samples_.size() > 32) samples_.removeFirst();
}

qint64 TaskEtaEstimator::remainingMs(
    qint64 remainingBytes, int remainingFiles, qint64 currentRemainingBytes,
    bool currentActive, qint64 currentProcessedBytes, qint64 currentElapsedMs,
    double currentCpuLoad) const {
  if (samples_.isEmpty()) return -1;

  double weightSum = 0.0;
  double weightedBytes = 0.0;
  double weightedDurationMs = 0.0;
  for (int index = 0; index < samples_.size(); ++index) {
    const Sample& sample = samples_.at(index);
    const double weight = sampleWeight(index, samples_.size(), sample.cpuLoad,
                                       currentCpuLoad);
    weightSum += weight;
    weightedBytes += sample.bytes * weight;
    weightedDurationMs += sample.durationMs * weight;
  }
  if (weightSum <= 0.0 || weightedDurationMs <= 0.0) return -1;

  const double bytesPerMillisecond = weightedBytes / weightedDurationMs;
  const double filesPerMillisecond = weightSum / weightedDurationMs;
  double estimateMs = 0.0;

  if (remainingBytes > 0 && bytesPerMillisecond > 0.0)
    estimateMs = remainingBytes / bytesPerMillisecond;
  if (remainingFiles > 0 && filesPerMillisecond > 0.0)
    estimateMs = std::max(estimateMs, remainingFiles / filesPerMillisecond);

  if (currentActive) {
    const qint64 remainingCurrentBytes = qMax<qint64>(0, currentRemainingBytes);
    const qint64 currentFileBytes = qMax<qint64>(
        0, currentProcessedBytes + remainingCurrentBytes);
    double currentByteMs = 0.0;
    if (remainingCurrentBytes > 0) {
      if (currentElapsedMs >= 250 && currentProcessedBytes > 0) {
        const double currentRate = static_cast<double>(currentProcessedBytes) /
                                   currentElapsedMs;
        const double blendedRate = bytesPerMillisecond > 0.0
            ? 0.35 * bytesPerMillisecond + 0.65 * currentRate
            : currentRate;
        if (blendedRate > 0.0)
          currentByteMs = remainingCurrentBytes / blendedRate;
      } else if (bytesPerMillisecond > 0.0) {
        currentByteMs = remainingCurrentBytes / bytesPerMillisecond;
      }
    }

    double currentFileMs = 0.0;
    if (filesPerMillisecond > 0.0) {
      if (currentFileBytes > 0) {
        currentFileMs = (static_cast<double>(remainingCurrentBytes) /
                         currentFileBytes) / filesPerMillisecond;
      } else {
        currentFileMs = 1.0 / filesPerMillisecond;
      }
    }
    estimateMs += std::max(currentByteMs, currentFileMs);
  }

  if (!qIsFinite(estimateMs) || estimateMs < 0.0) return -1;
  return qBound<qint64>(0, static_cast<qint64>(estimateMs),
      static_cast<qint64>(std::numeric_limits<int>::max()));
}

int combinedProgressPercent(int completedFiles, int totalFiles,
                            qint64 completedBytes, qint64 totalBytes) {
  if (totalFiles <= 0) return 0;
  const int boundedCompletedFiles = qBound(0, completedFiles, totalFiles);
  const double filePercent = 100.0 * boundedCompletedFiles / totalFiles;
  const qint64 boundedCompletedBytes = qBound<qint64>(0, completedBytes,
                                                       qMax<qint64>(0, totalBytes));
  const double dataPercent = totalBytes > 0
      ? 100.0 * boundedCompletedBytes / totalBytes
      : filePercent;
  if (boundedCompletedFiles >= totalFiles &&
      (totalBytes <= 0 || boundedCompletedBytes >= totalBytes))
    return 100;
  return qBound(0, static_cast<int>(std::min(filePercent, dataPercent)), 100);
}

}
