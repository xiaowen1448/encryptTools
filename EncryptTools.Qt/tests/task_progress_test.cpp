#include <QtCore>

#include <cmath>
#include <iostream>
#include <stdexcept>

#include "core/TaskProgress.h"

namespace {

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

void expectNear(qint64 actual, qint64 expected, qint64 tolerance,
                const char* message) {
  require(std::abs(actual - expected) <= tolerance, message);
}

}

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  try {
    using EncryptTools::TaskEtaEstimator;

    TaskEtaEstimator smallFiles;
    require(smallFiles.remainingMs(10240, 10) == -1,
            "ETA should be unavailable without samples");
    for (int index = 0; index < 10; ++index)
      smallFiles.addSample(1024, 100);
    expectNear(smallFiles.remainingMs(10240, 10), 1000, 2,
               "small-file ETA should match file throughput");

    TaskEtaEstimator largeFiles;
    for (int index = 0; index < 4; ++index)
      largeFiles.addSample(1000000, 1000);
    expectNear(largeFiles.remainingMs(10000000, 2), 10000, 5,
               "large-file ETA should match byte throughput");

    TaskEtaEstimator mixedFiles;
    mixedFiles.addSample(1000000, 1000);
    mixedFiles.addSample(1024, 100);
    require(mixedFiles.remainingMs(102400, 100) >= 5000,
            "mixed-file ETA should not ignore per-file overhead");

    TaskEtaEstimator currentFile;
    currentFile.addSample(1024, 100);
    expectNear(currentFile.remainingMs(0, 0, 1024, true), 100, 2,
               "current small file should include fixed processing time");

    require(EncryptTools::combinedProgressPercent(1103, 4496, 99, 100) == 99,
            "combined progress should follow data progress");
    require(EncryptTools::combinedProgressPercent(1, 2, 99, 100) == 99,
            "partial file data should contribute to overall progress");
    require(EncryptTools::combinedProgressPercent(77, 100, 99, 100) == 99,
            "skipped files must not reduce overall data progress");
    require(EncryptTools::combinedProgressPercent(8515, 8545, 174625779984,
                                                   230289129173) == 75,
            "skipped file bytes must count toward overall progress");
    require(EncryptTools::combinedProgressPercent(99, 100, 1, 100) == 1,
            "combined progress should respect data progress");
    require(EncryptTools::combinedProgressPercent(5, 10, 0, 0) == 50,
            "empty files should use file progress");
    require(EncryptTools::combinedProgressPercent(10, 10, 0, 0) == 100,
            "completed empty files should reach 100 percent");

    std::cout << "Task progress tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
