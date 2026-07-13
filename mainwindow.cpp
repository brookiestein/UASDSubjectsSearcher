#include "mainwindow.hpp"
#include "config.hpp"
#include "dataexporter.hpp"
#include "ui_mainwindow.h"

#include <OpenXLSX.hpp>
#include <QClipboard>
#include <QCompleter>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFuture>
#include <QJsonObject>
#include <QMessageBox>
#include <QProgressDialog>
#include <QRegularExpression>
#include <QRegularExpressionMatch>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QtConcurrent>
#include <array>
#include <format>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_ui(new Ui::MainWindow)
    , m_filterShortcut(
          QKeySequence(QKeyCombination(Qt::Modifier::CTRL, Qt::Key_F)), this)
    , m_openFileShortcut(
          QKeySequence(QKeyCombination(Qt::Modifier::CTRL, Qt::Key_O)), this)
{
    m_ui->setupUi(this);

    m_ui->subjectEdit->setPlaceholderText(
        tr("Por ejemplo: Matemáticas (presiona Enter al finalizar)"));
    m_ui->modeComboBox->addItems(
        {"Todas", "Virtual o por Internet", "Presencial"});

    configureTable();

    m_addMenu.addAction(tr("Agregar"));
    m_statusTimer.setInterval(5 * 1'000);

    m_exportMenu.addAction(tr("Al portapapeles"), this,
                           &MainWindow::onExportToClipboard);
    m_exportMenu.addAction(tr("A Excel"), this, &MainWindow::onExportToExcel);
    m_exportMenu.addAction(tr("A PDF"), this, &MainWindow::onExportToPDF);

    m_cacheFilename = QString("%1").arg(
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
    QDir dir(m_cacheFilename);
    if (!dir.exists())
        if (!dir.mkpath(m_cacheFilename))
            throw std::runtime_error("Could not create the cache environment.");
    m_cacheFilename +=
        QString("%1%2%3.json").arg(QDir::separator(), PROJECT_NAME);

    connect(m_ui->actionAbout, &QAction::triggered, this, &MainWindow::about);
    connect(m_ui->searchFileButton, &QPushButton::clicked, this,
            &MainWindow::onSearchFile);
    connect(&m_watcher, &QFutureWatcherBase::finished, this,
            &MainWindow::onFinishedReading);
    connect(m_ui->subjectEdit, &QLineEdit::returnPressed, this,
            &MainWindow::onFilter);
    connect(m_ui->modeComboBox, &QComboBox::currentIndexChanged, this,
            &MainWindow::onModeChanged);
    connect(m_ui->tableView, &QTableView::customContextMenuRequested, this,
            &MainWindow::onCustomContextMenuRequested);
    connect(&m_statusTimer, &QTimer::timeout, this, [this]() {
        m_ui->statusLabel->clear();
    });
    connect(m_ui->showSelectionButton, &QPushButton::clicked, this,
            &MainWindow::onShowSelection);
    connect(m_ui->clearSelectionButton, &QPushButton::clicked, this, [this]() {
        m_chosenSubjects.clear();
        m_ui->statusLabel->setText(tr("Selección limpiada."));
        m_statusTimer.start();
    });
    connect(m_ui->exportSubjectsButton, &QPushButton::clicked, this, [this]() {
        auto globalPos = m_ui->exportSubjectsButton->mapToGlobal(
            m_ui->exportSubjectsButton->rect().bottomLeft());
        Q_UNUSED(m_exportMenu.exec(globalPos));
    });
    connect(&m_filterShortcut, &QShortcut::activated, this, [this]() {
        m_ui->subjectEdit->setFocus();
    });
    connect(&m_openFileShortcut, &QShortcut::activated, this,
            &MainWindow::onSearchFile);
}

MainWindow::~MainWindow()
{
    delete m_ui;
}

void MainWindow::configureTable()
{
    QStringList headers {tr("NRC"),     tr("Asignatura"), tr("Profesor"),
                         tr("Sección"), tr("Modalidad"),  tr("Campus"),
                         tr("Horario"), tr("Días")};

    auto *model = new QStandardItemModel(this);
    model->setHorizontalHeaderLabels(headers);

    m_ui->tableView->setModel(model);
    m_ui->tableView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_ui->tableView->setSelectionBehavior(QAbstractItemView::SelectItems);
    m_ui->tableView->setEditTriggers(QTableView::NoEditTriggers);
    m_ui->tableView->horizontalHeader()->setSectionResizeMode(
        QHeaderView::Stretch);
    m_ui->tableView->setContextMenuPolicy(Qt::CustomContextMenu);
}

std::vector<Subject> MainWindow::read(QString filename,
                                      WorkerProgress *progressNotifier)
{
    OpenXLSX::XLDocument document;

    try {
        document.open(filename.toStdString());
    } catch (...) {
        return {};
    }

    if (!document.isOpen())
        return {};

    OpenXLSX::XLWorksheet worksheet {document.workbook().worksheet(1)};

    const uint32_t totalRows {worksheet.rowCount()};
    if (totalRows <= 1)
        return {};

    constexpr uint16_t nrcIndex {1};
    constexpr uint16_t subjectIndex {3};
    constexpr uint16_t teacherIndex {5};
    constexpr uint16_t sectionIndex {6};
    constexpr uint16_t modeIndex {7};
    constexpr uint16_t campusIndex {8};
    constexpr uint16_t scheduleIndex {14};
    constexpr uint16_t daysIndex {15};
    constexpr std::array<uint16_t, 8> targetColumns {
        nrcIndex,  subjectIndex, teacherIndex,  sectionIndex,
        modeIndex, campusIndex,  scheduleIndex, daysIndex
    };
    constexpr std::size_t columnsToRead {targetColumns.size()};

    std::vector<std::vector<OpenXLSX::XLCellValue>> matrix {
        totalRows - 1, std::vector<OpenXLSX::XLCellValue>(columnsToRead)
    };

    for (uint32_t row {3}; row <= totalRows; ++row) {
        if (progressNotifier && progressNotifier->isCancelled.load()) {
            document.close();
            return {};
        }

        for (uint16_t column {}; column < columnsToRead; ++column)
            matrix[row - 3][column] =
                worksheet.cell(row, targetColumns[column]).value();

        if (progressNotifier && totalRows > 1) {
            int percentage = static_cast<int>((row * 80) / totalRows);
            emit progressNotifier->progressChanged(percentage);
        }
    }
    document.close();

    bool openmpCancelled {false};
    std::vector<Subject> subjects(totalRows - 2);

#pragma omp parallel for shared(matrix, subjects, totalRows, openmpCancelled,  \
                                    progressNotifier) default(none)
    for (uint32_t row = 3; row <= totalRows; ++row) {
        if (openmpCancelled)
            continue;

        if (progressNotifier && progressNotifier->isCancelled.load()) {
            openmpCancelled = true;
            continue;
        }

        for (std::size_t i {}; i < columnsToRead; ++i) {
            subjects[row - 3].nrc = matrix[row - 3][i].getString();
        }

        subjects[row - 3].nrc = matrix[row - 3][0].getString();
        subjects[row - 3].name = matrix[row - 3][1].getString();
        subjects[row - 3].teacher = matrix[row - 3][2].getString();
        subjects[row - 3].section = matrix[row - 3][3].getString();
        subjects[row - 3].mode = matrix[row - 3][4].getString();
        subjects[row - 3].campus = matrix[row - 3][5].getString();
        subjects[row - 3].schedule = matrix[row - 3][6].getString();
        subjects[row - 3].days = matrix[row - 3][7].getString();
    }

    if (openmpCancelled)
        return {};
    if (progressNotifier)
        emit progressNotifier->progressChanged(100);

    return subjects;
}

void MainWindow::saveCache()
{
    QFileInfo fileInfo(m_ui->fileEdit->text());
    QJsonObject cache;
    cache["filename"] = fileInfo.absoluteFilePath();
    cache["size"] = fileInfo.size();
    cache["lastModified"] = fileInfo.lastModified().toString(Qt::ISODateWithMs);

    QFile cacheFile(m_cacheFilename);
    if (!cacheFile.open(QIODevice::WriteOnly)) {
        qCritical().noquote()
            << tr("Could not save cache. I'll have to read "
                  "the whole spreadsheet the next time.\nError message: %1")
                   .arg(cacheFile.errorString());
        return;
    }

    QJsonArray subjects;
    for (const auto &subject : m_subjects) {
        QJsonObject sjct;
        sjct["nrc"] = QString::fromStdString(subject.nrc);
        sjct["name"] = QString::fromStdString(subject.name);
        sjct["teacher"] = QString::fromStdString(subject.teacher);
        sjct["section"] = QString::fromStdString(subject.section);
        sjct["mode"] = QString::fromStdString(subject.mode);
        sjct["campus"] = QString::fromStdString(subject.campus);
        sjct["schedule"] = QString::fromStdString(subject.schedule);
        sjct["days"] = QString::fromStdString(subject.days);

        subjects.append(sjct);
    }

    cache["subjects"] = subjects;
    cacheFile.write(QJsonDocument(cache).toJson());
}

void MainWindow::setTableData(const std::vector<Subject> &subjects)
{
    auto *model = qobject_cast<QStandardItemModel *>(m_ui->tableView->model());
    Q_ASSERT_X(model, Q_FUNC_INFO,
               "Could not get a QStandardItemModel from the QTableView!");

    int rowCount {model->rowCount()};
    for (int i {}; i < rowCount; ++i)
        model->removeRow(0);

    const QString mode {m_ui->modeComboBox->currentText()};
    QStringList subjectNames;

    for (const auto &subject : subjects) {
        if (mode != "Todas" && mode != QString::fromStdString(subject.mode))
            continue;

        rowCount = model->rowCount();
        model->insertRow(rowCount);
        model->setItem(rowCount, 0,
                       new QStandardItem(QString::fromStdString(subject.nrc)));
        model->setItem(rowCount, 1,
                       new QStandardItem(QString::fromStdString(subject.name)));
        model->setItem(
            rowCount, 2,
            new QStandardItem(QString::fromStdString(subject.teacher)));
        model->setItem(
            rowCount, 3,
            new QStandardItem(QString::fromStdString(subject.section)));
        model->setItem(rowCount, 4,
                       new QStandardItem(QString::fromStdString(subject.mode)));
        model->setItem(
            rowCount, 5,
            new QStandardItem(QString::fromStdString(subject.campus)));
        model->setItem(
            rowCount, 6,
            new QStandardItem(QString::fromStdString(subject.schedule)));
        model->setItem(rowCount, 7,
                       new QStandardItem(QString::fromStdString(subject.days)));

        subjectNames << QString::fromStdString(subject.name);
    }
}

std::optional<Subject>
MainWindow::isScheduleAlreadyAdded(const Subject &subjectBeingAdded)
{
    if (m_chosenSubjects.empty())
        return std::nullopt;

    QRegularExpression scheduleRegex(R"([0-9]{2} a [0-9]{2})");
    auto match =
        scheduleRegex.match(QString::fromStdString(subjectBeingAdded.schedule));
    if (not match.hasMatch())
        return std::nullopt;

    int from {};
    int to {};
    int start {};

    try {
        from = std::stoi(subjectBeingAdded.schedule.substr(start, 2));
        start = subjectBeingAdded.schedule.find_last_of(' ') + 1;
        to = std::stoi(subjectBeingAdded.schedule.substr(start, 2));
    } catch (...) {
        return std::nullopt;
    }

    auto splitDays = [](const std::string &days) -> QStringList {
        QStringList daysBeingAdded;
        for (int i {}; i < days.size(); ++i) {
            daysBeingAdded << QString::fromStdString(days.substr(i, 2));
        }
        return daysBeingAdded;
    };

    auto daysBeingAdded = splitDays(subjectBeingAdded.days);

    for (const auto &subject : m_chosenSubjects) {
        match = scheduleRegex.match(QString::fromStdString(subject.schedule));
        if (not match.hasMatch())
            continue;

        auto days = splitDays(subject.days);
        bool found {false};
        for (const auto &day : daysBeingAdded) {
            if (days.contains(day)) {
                found = true;
                break;
            }
        }

        if (not found)
            continue;

        try {
            int s {};
            int f = std::stoi(subject.schedule.substr(s, 2));
            s = subject.schedule.find_last_of(' ') + 1;
            int t = std::stoi(subject.schedule.substr(s, 2));

            if ((from >= f && from <= t) || (to < f))
                return subject;
        } catch (...) {
            continue;
        }
    }

    return std::nullopt;
}

bool MainWindow::isCacheValid(const QString &filename)
{
    QFileInfo fileInfo(filename);
    if (not fileInfo.exists())
        return false;

    QFile cacheFile(m_cacheFilename);
    if (!cacheFile.exists())
        return false;
    if (!cacheFile.open(QIODevice::ReadOnly)) {
        qCritical().noquote()
            << tr("Could not open cache file: %1. I'll have to read the whole "
                  "spreadsheet!\nError message: %2")
                   .arg(m_cacheFilename, cacheFile.errorString());
        return false;
    }

    cacheFile.seek(0);

    auto object = QJsonDocument::fromJson(cacheFile.readAll());
    if (object.isNull())
        return false;

    qint64 currentSize {fileInfo.size()};
    auto currentMTime {fileInfo.lastModified().toString(Qt::ISODateWithMs)};

    return currentSize == object["size"].toVariant().toLongLong() &&
           currentMTime == object["lastModified"].toString();
}

[[nodiscard("If false, you need to read the whole spreadsheet.")]] bool
MainWindow::readFromCache()
{
    QFile cacheFile(m_cacheFilename);
    if (!cacheFile.open(QIODevice::ReadOnly)) {
        qCritical().noquote()
            << tr("Could not open cache file: %1. I'll have to read the whole "
                  "spreadsheet!\nError message: %2")
                   .arg(m_cacheFilename, cacheFile.errorString());
        return false;
    }

    cacheFile.seek(0);

    QJsonParseError parseError;
    auto document = QJsonDocument::fromJson(cacheFile.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        qCritical().noquote()
            << tr("Failed to parse cache file: %1.\nError message: %2")
                   .arg(m_cacheFilename, parseError.errorString());
        return false;
    }

    QJsonObject cache(document.object());
    auto subjects = cache["subjects"].toArray();

    qInfo().noquote() << tr("Reading cache. Found %1 subjects.")
                             .arg(QString::number(subjects.size()));

    for (const QJsonValue &value : subjects) {
        auto subject = value.toObject();
        m_subjects.push_back(
            {.nrc = subject["nrc"].toString().toStdString(),
             .name = subject["name"].toString().toStdString(),
             .teacher = subject["teacher"].toString().toStdString(),
             .section = subject["section"].toString().toStdString(),
             .mode = subject["mode"].toString().toStdString(),
             .campus = subject["campus"].toString().toStdString(),
             .schedule = subject["schedule"].toString().toStdString(),
             .days = subject["days"].toString().toStdString()});
    }

    setTableData(m_subjects);
    return true;
}

void MainWindow::onSearchFile()
{
    auto filename = QFileDialog::getOpenFileName(
        this, tr("Abrir archivo de programación docente"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
        tr("Hojas de Cálculo (*.xls *.xlsx)"));

    if (filename.isEmpty())
        return;

    m_subjects.clear();
    m_ui->fileEdit->setText(filename);
    m_ui->searchFileButton->setEnabled(false);

    if (isCacheValid(filename) and readFromCache()) {
        m_ui->searchFileButton->setEnabled(true);
        return;
    }

    auto *progressDialog =
        new QProgressDialog(tr("Leyendo archivo, por favor, espera..."),
                            tr("Cancelar"), 0, 100, this);
    progressDialog->setWindowModality(Qt::WindowModal);

    auto *progressNotifier = new WorkerProgress;

    connect(progressNotifier, &WorkerProgress::progressChanged, progressDialog,
            &QProgressDialog::setValue);

    connect(&m_watcher, &QFutureWatcherBase::finished, progressDialog,
            &QProgressDialog::accept);
    connect(&m_watcher, &QFutureWatcherBase::finished, progressDialog,
            &QProgressDialog::deleteLater);
    connect(&m_watcher, &QFutureWatcherBase::finished, progressNotifier,
            &WorkerProgress::deleteLater);

    QFuture<std::vector<Subject>> future {QtConcurrent::run(
        &MainWindow::read, this, filename, progressNotifier)};

    connect(progressDialog, &QProgressDialog::canceled, [progressNotifier]() {
        progressNotifier->isCancelled.store(true);
    });

    m_watcher.setFuture(future);
}

void MainWindow::onFinishedReading()
{
    m_ui->searchFileButton->setEnabled(true);
    m_subjects = m_watcher.result();

    QStringList subjectNames;
    std::for_each(m_subjects.begin(), m_subjects.end(),
                  [&subjectNames](const Subject &subject) {
                      subjectNames << QString::fromStdString(subject.name);
                  });
    auto *completer = new QCompleter(subjectNames, this);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    m_ui->subjectEdit->setCompleter(completer);

    setTableData(m_subjects);
    QThreadPool::globalInstance()->start([this]() {
        saveCache();
    });
}

void MainWindow::onFilter()
{
    auto mode = m_ui->modeComboBox->currentText();
    auto criteria = m_ui->subjectEdit->text().trimmed().toLower();
    if (criteria.isEmpty()) {
        if (int rowCount = m_ui->tableView->model()->rowCount();
            rowCount == m_subjects.size())
            return;
        else if (!m_filteredSubjects.empty() &&
                 rowCount == m_filteredSubjects.size())
            return;

        m_filteredSubjects.clear();

        if (mode == "Todas") {
            setTableData(m_subjects);
            return;
        } else {
            onModeChanged(m_ui->modeComboBox->currentIndex());
        }
    }

    m_filteredSubjects.clear();

    for (const auto &subject : m_subjects) {
        if (!QString::fromStdString(subject.name)
                 .contains(criteria, Qt::CaseInsensitive))
            continue;

        if (mode.isEmpty())
            m_filteredSubjects.push_back(subject);
        else if (QString::fromStdString(subject.mode)
                     .contains(mode, Qt::CaseInsensitive))
            m_filteredSubjects.push_back(subject);
    }

    setTableData(m_filteredSubjects);
}

void MainWindow::onModeChanged(int index)
{
    auto criteria = m_ui->subjectEdit->text().trimmed();
    auto mode = m_ui->modeComboBox->currentText();
    if (!index) {
        if (criteria.isEmpty())
            setTableData(m_subjects);
        else
            onFilter();
        return;
    }

    m_filteredSubjects.clear();
    for (const auto &subject : m_subjects) {
        if (!QString::fromStdString(subject.mode)
                 .contains(mode, Qt::CaseInsensitive)) {
            continue;
        }

        if (criteria.isEmpty()) {
            m_filteredSubjects.push_back(subject);
        } else {
            if (QString::fromStdString(subject.name)
                    .contains(criteria, Qt::CaseInsensitive)) {
                m_filteredSubjects.push_back(subject);
            }
        }
    }

    setTableData(m_filteredSubjects);
}

void MainWindow::onCustomContextMenuRequested(const QPoint &pos)
{
    auto *tableView = qobject_cast<QTableView *>(sender());
    Q_ASSERT_X(tableView, Q_FUNC_INFO,
               "Couldn't infer the table view that was just right-clicked.");
    auto *model = qobject_cast<QStandardItemModel *>(tableView->model());
    Q_ASSERT_X(model, Q_FUNC_INFO,
               "Couldn't get a QStandardItemModel from the QTableView.");

    if (!model->rowCount())
        return;

    QModelIndex index {tableView->indexAt(pos)};
    Q_ASSERT_X(index.isValid(), Q_FUNC_INFO,
               "QModelIndex is not valid. This is likely a bug!");

    auto globalPos = tableView->viewport()->mapToGlobal(pos);
    auto *action = m_addMenu.exec(globalPos);
    if (!action)
        return; // User didn't click on add.

    int row {index.row()};
    auto *item = model->item(row, 0);
    auto subject = std::find_if(
        m_subjects.begin(), m_subjects.end(), [item](const auto &subject) {
            return QString::fromStdString(subject.nrc) == item->text();
        });
    Q_ASSERT_X(subject != m_subjects.end(), Q_FUNC_INFO,
               "Couldn't find the subject the user wanted to add. This is "
               "likely a bug!");

    if (auto s = isScheduleAlreadyAdded(*subject); s.has_value()) {
        QMessageBox::critical(this, tr("Error"),
                              tr("Esta asignatura, %1, empalma con la "
                                 "asignatura, %2, anteriormente agregada.")
                                  .arg(subject->name, s.value().name));
        return;
    }

    m_chosenSubjects.insert(*subject);
    m_ui->statusLabel->setText(
        tr("Se agregó la asignatura: %1.").arg(subject->name));
    m_statusTimer.start();
}

void MainWindow::onShowSelection()
{
    if (m_chosenSubjects.empty()) {
        m_ui->statusLabel->setText(tr("La selección está vacía."));
        m_statusTimer.start();
        return;
    }

    bool underADarkTheme =
        QColor(QApplication::palette().color(QPalette::Window)).lightness() <
        128;

    std::string borderColor = underADarkTheme ? "white" : "black";

    std::string text {std::format(
        "<h2 style=\"text-align: center;\">Asignaturas Seleccionadas</h2>"
        "<table style=\"border-collapse: collapse; width: 100%;\">"
        "<tr style=\"background-color: #f2f2f2;\">"
        "<th style=\"border: 1px solid #dddddd; text-align: left; padding: "
        "8px;\">NRC</th>"
        "<th style=\"border: 1px solid #dddddd; text-align: left; padding: "
        "8px;\">Asignatura</th>"
        "<th style=\"border: 1px solid #dddddd; text-align: left; padding: "
        "8px;\">Profesor</th>"
        "<th style=\"border: 1px solid #dddddd; text-align: left; padding: "
        "8px;\">Sección</th>"
        "<th style=\"border: 1px solid #dddddd; text-align: left; padding: "
        "8px;\">Modalidad</th>"
        "<th style=\"border: 1px solid #dddddd; text-align: left; padding: "
        "8px;\">Campus</th>"
        "<th style=\"border: 1px solid #dddddd; text-align: left; padding: "
        "8px;\">Horario</th>"
        "<th style=\"border: 1px solid #dddddd; text-align: left; padding: "
        "8px;\">Días</th>"
        "</tr>",
        borderColor)};

    for (const auto &subject : m_chosenSubjects) {
        text += std::format("<tr style=\"border: 2px solid {};\">"
                            "<td style=\"border: 1px solid #dddddd; "
                            "text-align: left; padding: 8px;\">{}</td>"
                            "<td style=\"border: 1px solid #dddddd; "
                            "text-align: left; padding: 8px;\">{}</td>"
                            "<td style=\"border: 1px solid #dddddd; "
                            "text-align: left; padding: 8px;\">{}</td>"
                            "<td style=\"border: 1px solid #dddddd; "
                            "text-align: left; padding: 8px;\">{}</td>"
                            "<td style=\"border: 1px solid #dddddd; "
                            "text-align: left; padding: 8px;\">{}</td>"
                            "<td style=\"border: 1px solid #dddddd; "
                            "text-align: left; padding: 8px;\">{}</td>"
                            "<td style=\"border: 1px solid #dddddd; "
                            "text-align: left; padding: 8px;\">{}</td>"
                            "<td style=\"border: 1px solid #dddddd; "
                            "text-align: left; padding: 8px;\">{}</td>"
                            "</tr>",
                            borderColor, subject.nrc, subject.name,
                            subject.teacher, subject.section, subject.mode,
                            subject.campus, subject.schedule, subject.days);
    }

    text += "</table>";

    QMessageBox messageBox;
    messageBox.setWindowTitle(tr("Asignaturas Seleccionadas"));
    messageBox.setMinimumSize(1200, 600);
    messageBox.setTextFormat(Qt::RichText);
    messageBox.setText(QString::fromStdString(text));
    messageBox.addButton(tr("Aceptar"), QMessageBox::AcceptRole);
    messageBox.exec();
}

void MainWindow::onExportToClipboard()
{
    if (m_chosenSubjects.empty()) {
        m_ui->statusLabel->setText(tr("La selección está vacía."));
        m_statusTimer.start();
        return;
    }

    QString subjects;
    for (const auto &s : m_chosenSubjects)
        subjects += QString("%1: %2 -> %3\n").arg(s.name, s.nrc, s.days);
    QApplication::clipboard()->setText(subjects);
    m_ui->statusLabel->setText(tr("Asignaturas copiadas al portapapeles."));
    m_statusTimer.start();
}

void MainWindow::onExportToExcel()
{
    if (m_chosenSubjects.empty()) {
        m_ui->statusLabel->setText(tr("La selección está vacía."));
        m_statusTimer.start();
        return;
    }

    auto exporter = new DataExporter(m_chosenSubjects, this);
    connect(exporter, &DataExporter::error, this,
            [this](const QString &reason) {
                QMessageBox::critical(this, tr("Error"), reason);
            });
    connect(exporter, &DataExporter::error, exporter,
            &DataExporter::deleteLater);
    connect(exporter, &DataExporter::done, this, [this]() {
        QMessageBox::information(this, tr("Éxito"),
                                 tr("Asignaturas exportadas correctamente."));
    });
    connect(exporter, &DataExporter::done, exporter,
            &DataExporter::deleteLater);
    auto filename = QFileDialog::getSaveFileName(
        this, tr("Exportar asignaturas a Excel"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
        tr("Hoja de Cálculo (*.xlsx)"));
    if (filename.isEmpty()) {
        exporter->deleteLater();
        return;
    }
    if (not filename.endsWith(".xlsx"))
        filename += ".xlsx";
    QThreadPool::globalInstance()->start([exporter, filename]() {
        exporter->to(DataExporter::Format::Excel, filename);
    });
}

void MainWindow::onExportToPDF()
{
}

void MainWindow::about(bool triggered)
{
    auto text =
        QString(
            "<h2 style=\"text-align: center;\">%1</h2>"
            "<p style=\"font-size: 14px;\"><b>Versión:</b> <span "
            "style=\"text-align: "
            "justify;\">%2</span></p>"
            "<p style=\"font-size: 14px;\"><b>Descripción:</b> "
            "<span style=\"text-align: "
            "justify;\">%3</span></p>"
            "<p style=\"font-size: 14px;\"><b>Autor:</b> <span "
            "style=\"text-align: "
            "justify;\">%4</span></p>"
            "<a style=\"font-size: 14px;\" href=\"mailto:%5\">Contáctame</a>")
            .arg(PROJECT_NAME, PROJECT_VERSION, PROJECT_DESCRIPTION, AUTHOR,
                 AUTHOR_MAIL);
    QMessageBox messageBox;
    messageBox.setWindowTitle(tr("%1 - Acerca de").arg(PROJECT_NAME));
    messageBox.setTextFormat(Qt::RichText);
    messageBox.setText(text);
    messageBox.addButton(tr("Aceptar"), QMessageBox::AcceptRole);
    messageBox.exec();
}
