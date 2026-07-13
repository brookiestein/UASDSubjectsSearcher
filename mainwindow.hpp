#ifndef MAINWINDOW_HPP
#define MAINWINDOW_HPP

#include <QAction>
#include <QFutureWatcher>
#include <QMainWindow>
#include <QMenu>
#include <QPoint>
#include <QShortcut>
#include <QTimer>
#include <optional>
#include <set>
#include <vector>

#include "subject.hpp"
#include "workerprogress.hpp"

QT_BEGIN_NAMESPACE
namespace Ui
{
class MainWindow;
}
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

    void configureTable();
    bool isCacheValid(const QString &filename);
    bool readFromCache();
    std::vector<Subject> read(QString filename,
                              WorkerProgress *progressNotifier);
    void saveCache();
    void setTableData(const std::vector<Subject> &subjects);
    std::optional<Subject>
    isScheduleAlreadyAdded(const Subject &subjectBeingAdded);

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void about([[maybe_unused]] bool triggered);
    void onSearchFile();
    void onFinishedReading();
    void onFilter();
    void onModeChanged(int index);
    void onCustomContextMenuRequested(const QPoint &pos);
    void onShowSelection();
    void onExportToClipboard();
    void onExportToExcel();
    void onExportToPDF();

private:
    Ui::MainWindow *m_ui;
    std::vector<Subject> m_subjects;
    std::vector<Subject> m_filteredSubjects;
    std::set<Subject> m_chosenSubjects;
    QFutureWatcher<decltype(m_subjects)> m_watcher;
    QTimer m_statusTimer;
    QMenu m_addMenu;
    QMenu m_exportMenu;
    QString m_cacheFilename;
    QShortcut m_filterShortcut;
    QShortcut m_openFileShortcut;
};
#endif // MAINWINDOW_HPP
