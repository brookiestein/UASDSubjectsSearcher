#include "dataexporter.hpp"

#include <OpenXLSX.hpp>
#include <utility>

DataExporter::DataExporter(const std::set<Subject> &subjects, QObject *parent)
    : m_subjects(subjects)
    , QObject {parent}
{
}

bool DataExporter::toExcel(const QString &filename)
{
    if (m_subjects.empty()) {
        emit error(tr("Could not export data to excel: there are no subjects "
                      "to export."));
        return false;
    }

    std::string file {filename.toStdString()};
    OpenXLSX::XLDocument document;

    try {
        document.create(file, true);
    } catch (const OpenXLSX::XLException &ex) {
        emit error(tr("Failed to export data to excel: %1").arg(ex.what()));
        return false;
    }

    document.workbook().addWorksheet("Asignaturas seleccionadas");
    auto worksheet = document.workbook().worksheet(1);

    int row {1};
    int column {1};
    for (const auto &header : m_subjects.begin()->headers)
        worksheet.cell(row, column++).value().set(header);

    ++row;
    column = 1;
    for (const auto &subject : m_subjects) {
        worksheet.cell(row, column++).value().set(subject.nrc);
        worksheet.cell(row, column++).value().set(subject.name);
        worksheet.cell(row, column++).value().set(subject.teacher);
        worksheet.cell(row, column++).value().set(subject.section);
        worksheet.cell(row, column++).value().set(subject.mode);
        worksheet.cell(row, column++).value().set(subject.campus);
        worksheet.cell(row, column++).value().set(subject.schedule);
        worksheet.cell(row, column++).value().set(subject.days);
        ++row;
        column = 1;
    }

    document.save();
    emit done();
    return true;
}

bool DataExporter::toPDF(const QString &filename)
{
    std::string file {filename.toStdString()};
    emit error(tr("To be implemented."));
    return false;
}

bool DataExporter::to(Format format, const QString &filename)
{
    switch (format) {
    case Format::Excel:
        return toExcel(filename);
    case Format::PDF:
        return toPDF(filename);
    }

    std::unreachable();
}
