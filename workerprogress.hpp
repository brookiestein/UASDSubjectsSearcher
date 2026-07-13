#ifndef WORKERPROGRESS_HPP
#define WORKERPROGRESS_HPP

#include <QObject>
#include <atomic>

class WorkerProgress : public QObject
{
    Q_OBJECT
signals:
    void progressChanged(int value);

public:
    std::atomic<bool> isCancelled {false};
};

#endif // WORKERPROGRESS_HPP
