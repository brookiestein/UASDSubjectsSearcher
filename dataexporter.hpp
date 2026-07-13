#ifndef DATAEXPORTER_HPP
#define DATAEXPORTER_HPP

#include <QObject>
#include <set>

#include "subject.hpp"

class DataExporter : public QObject
{
    Q_OBJECT

    bool toExcel(const QString &filename);
    bool toPDF(const QString &filename);

public:
    explicit DataExporter(const std::set<Subject> &subjects,
                          QObject *parent = nullptr);
    enum class Format { Excel, PDF };
    bool to(Format format, const QString &filename);

signals:
    void error(const QString &reason);
    void done();

private:
    const std::set<Subject> &m_subjects;
};

#endif // DATAEXPORTER_HPP
