// 
// Shijima-Qt - Cross-platform shimeji simulation app for desktop
// Copyright (C) 2025 pixelomer
// 
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
// 
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
// 
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.
// 

#include "ShijimaManager.hpp"
#include <cmath>
#include <exception>
#include <filesystem>
#include <iostream>
#include <QVariant>
#include <QVBoxLayout>
#include <QWidget>
#include <QCloseEvent>
#include <QMenuBar>
#include <QFileDialog>
#include <QPushButton>
#include <QWindow>
#include <QTextStream>
#include <QGuiApplication>
#include <QFile>
#include <QDesktopServices>
#include <QScreen>
#include <QRandomGenerator>
#include <QTimer>
#include "PlatformWidget.hpp"
#include "ShijimaLicensesDialog.hpp"
#include "ShijimaWidget.hpp"
#include <QDirIterator>
#include <QDesktopServices>
#include <shijima/mascot/factory.hpp>
#include <shimejifinder/analyze.hpp>
#include <QStandardPaths>
#include "ForcedProgressDialog.hpp"
#include <QAbstractItemModel>
#include <QAction>
#include <QCoreApplication>
#include <QCursor>
#include <QDesktopServices>
#include <QFileDialog>
#include <QItemSelectionModel>
#include <QKeySequence>
#include <QListWidget>
#include <QMessageBox>
#include <QInputDialog>
#include <QUrl>
#include <QtConcurrent>
#include <string>
#include <QLabel>
#include <QFormLayout>
#include <QColorDialog>
#include <cstring>
#include <cstdint>
#if defined(_WIN32)
#include <winsock2.h>
#include <windows.h>
#endif

#define SHIJIMAQT_SUBTICK_COUNT 4

using namespace shijima;

static QString colorToString(QColor const& color) {
    auto rgb = color.toRgb();
    std::array<char, 8> buf;
    snprintf(&buf[0], buf.size(), "#%02hhX%02hhX%02hhX",
        (uint8_t)rgb.red(), (uint8_t)rgb.green(),
        (uint8_t)rgb.blue());
    buf[buf.size()-1] = 0;
    return QString { &buf[0] };
}

// https://stackoverflow.com/questions/34135624/-/54029758#54029758
static void dispatchToMainThread(std::function<void()> callback) {
    QTimer *timer = new QTimer;
    timer->moveToThread(qApp->thread());
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, [timer, callback]() {
        callback();
        timer->deleteLater();
    });
    QMetaObject::invokeMethod(timer, "start", Qt::QueuedConnection, Q_ARG(int, 0));
}

static ShijimaManager *m_defaultManager = nullptr;

ShijimaManager *ShijimaManager::defaultManager() {
    if (m_defaultManager == nullptr) {
        m_defaultManager = new ShijimaManager;
    }
    return m_defaultManager;
}

void ShijimaManager::finalize() {
    if (m_defaultManager != nullptr) {
        delete m_defaultManager;
        m_defaultManager = nullptr;
    }
}

void ShijimaManager::killAll() {
    for (auto mascot : m_mascots) {
        mascot->markForDeletion();
    }
}

void ShijimaManager::restoreWindows() {
#if defined(_WIN32)
    for (auto it = m_movedWindows.begin(); it != m_movedWindows.end();) {
        HWND hwnd = reinterpret_cast<HWND>(it->first);
        DWORD pid = 0;
        if (!IsWindow(hwnd) ||
            GetWindowThreadProcessId(hwnd, &pid) == 0 ||
            static_cast<long>(pid) != it->second) {
            it = m_movedWindows.erase(it);
            continue;
        }

        RECT rect {};
        if (!GetWindowRect(hwnd, &rect)) {
            ++it;
            continue;
        }

        HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO monitorInfo {};
        monitorInfo.cbSize = sizeof(monitorInfo);
        if (monitor == nullptr || !GetMonitorInfoW(monitor, &monitorInfo)) {
            ++it;
            continue;
        }

        const RECT &workArea = monitorInfo.rcWork;
        bool outsideWorkArea =
            rect.right <= workArea.left + 100 ||
            rect.bottom <= workArea.top + 100 ||
            rect.left >= workArea.right - 100 ||
            rect.top >= workArea.bottom - 100;

        if (outsideWorkArea) {
            // Same recovery rule as Shimeji-ee: bring the window back
            // with a 100-pixel margin inside its monitor's work area.
            int targetX = workArea.left + 100;
            int targetY = workArea.top + 100;
            int width = rect.right - rect.left;
            int height = rect.bottom - rect.top;
            if (!MoveWindow(hwnd, targetX, targetY, width, height, TRUE)) {
                ++it;
                continue;
            }
            BringWindowToTop(hwnd);
        }

        it = m_movedWindows.erase(it);
    }
#endif
}

void ShijimaManager::killAll(QString const& name) {
    for (auto mascot : m_mascots) {
        if (mascot->mascotName() == name) {
            mascot->markForDeletion();
        }
    }
}

void ShijimaManager::killAllButOne(ShijimaWidget *widget) {
    for (auto mascot : m_mascots) {
        if (widget == mascot) {
            continue;
        }
        mascot->markForDeletion();
    }
}

void ShijimaManager::killAllButOneOfSameSpecies(ShijimaWidget *widget) {
    if (widget == nullptr) {
        return;
    }
    const QString speciesName = widget->mascotName();
    for (auto mascot : m_mascots) {
        if (mascot != widget && mascot->mascotName() == speciesName) {
            mascot->markForDeletion();
        }
    }
}

void ShijimaManager::killAllButOne(QString const& name) {
    bool foundOne = false;
    for (auto mascot : m_mascots) {
        if (mascot->mascotName() == name) {
            if (!foundOne) {
                foundOne = true;
                continue;
            }
            mascot->markForDeletion();
        }
    }
}

void ShijimaManager::loadData(MascotData *data) {
    if (data != nullptr && data->valid()) {
        shijima::mascot::factory::tmpl tmpl;
        tmpl.actions_xml = data->actionsXML().toStdString();
        tmpl.behaviors_xml = data->behaviorsXML().toStdString();
        tmpl.name = data->name().toStdString();
        tmpl.path = data->path().toStdString();
        m_factory.register_template(tmpl);
        m_loadedMascots.insert(data->name(), data);
        m_loadedMascotsById.insert(data->id(), data);
        std::cout << "Loaded mascot: " << data->name().toStdString() << std::endl;
    }
    else {
        throw std::runtime_error("loadData() called with invalid data");
    }
}

void ShijimaManager::loadDefaultMascot() {
    auto data = new MascotData { "@", m_idCounter++ };
    loadData(data);
}

QMap<QString, MascotData *> const& ShijimaManager::loadedMascots() {
    return m_loadedMascots;
}

QMap<int, MascotData *> const& ShijimaManager::loadedMascotsById() {
    return m_loadedMascotsById;
}

std::list<ShijimaWidget *> const& ShijimaManager::mascots() {
    return m_mascots;
}

std::map<int, ShijimaWidget *> const& ShijimaManager::mascotsById() {
    return m_mascotsById;
}


void ShijimaManager::reloadMascot(QString const& name) {
    if (m_loadedMascots.contains(name) && !m_loadedMascots[name]->deletable()) {
        std::cout << "Refusing to unload mascot: " << name.toStdString()
            << std::endl;
        return;
    }
    MascotData *data = nullptr;
    try {
        data = new MascotData { m_mascotsPath + QDir::separator() + name + ".mascot",
            m_idCounter++ };
    }
    catch (std::exception &ex) {
        std::cerr << "couldn't load mascot: " << name.toStdString() << std::endl;
        std::cerr << ex.what() << std::endl;
    }
    if (m_loadedMascots.contains(name)) {
        MascotData *data = m_loadedMascots[name];
        m_factory.deregister_template(name.toStdString());
        data->unloadCache();
        killAll(name);
        m_loadedMascots.remove(name);
        m_loadedMascotsById.remove(data->id());
        delete data;
        std::cout << "Unloaded mascot: " << name.toStdString() << std::endl;
    }
    if (data != nullptr) {
        if (data->name() != name) {
            throw std::runtime_error("Impossible condition: New mascot name is incorrect");
        }
        loadData(data);
    }
    m_listItemsToRefresh.insert(name);
}

void ShijimaManager::importAction() {
    auto paths = QFileDialog::getOpenFileNames(this, "Choose shimeji archive...");
    if (paths.isEmpty()) {
        return;
    }
    importWithDialog(paths);
}

void ShijimaManager::quitAction() {
    m_allowClose = true;
    close();
}

void ShijimaManager::beginShutdown() {
    {
        auto lock = acquireLock();
        if (m_shutdownInProgress) {
            return;
        }
        m_shutdownInProgress = true;
        // Release API requests waiting for a manager tick. New requests must
        // not enqueue callbacks after shutdown has started.
        m_tickCallbacks.clear();
        m_hasTickCallbacks = false;
    }
    m_tickCallbackCompletion.notify_all();

    // Stop the HTTP listener synchronously after releasing pending API requests.
    qApp->setQuitOnLastWindowClosed(false);
    m_httpApi.stop();
    QCoreApplication::quit();
}

void ShijimaManager::deleteAction() {
    if (m_loadedMascots.size() == 0) {
        return;
    }
    auto selected = m_listWidget.selectedItems();
    for (long i=(long)selected.size()-1; i>=0; --i) {
        auto mascotData = m_loadedMascots[selected[i]->text()];
        if (!mascotData->deletable()) {
            selected.remove(i);
        }
    }
    if (selected.size() == 0) {
        return;
    }
    QString msg = "Are you sure you want to delete these shimeji?";
    for (long i=0; i<selected.size() && i<5; ++i) {
        msg += "\n* " + selected[i]->text();
    }
    if (selected.size() > 5) {
        msg += "\n... and " + QString::number(selected.size() - 5) + " other(s)";
    }
    QMessageBox msgBox { this };
    msgBox.setWindowTitle("Delete shimeji");
    msgBox.setText(msg);
    msgBox.setStandardButtons(QMessageBox::StandardButton::Yes |
        QMessageBox::StandardButton::No);
    msgBox.setIcon(QMessageBox::Icon::Question);
    int ret = msgBox.exec();
    if (ret == QMessageBox::StandardButton::Yes) {
        for (auto item : selected) {
            auto mascotData = m_loadedMascots[item->text()];
            if (!mascotData->deletable()) {
                continue;
            }
            std::filesystem::path path = mascotData->path().toStdString();
            std::cout << "Deleting mascot: " << item->text().toStdString() << std::endl;
            try {
                // remove_all(path) could be dangerous
                std::filesystem::remove_all(path / "img");
                std::filesystem::remove_all(path / "sound");
                std::filesystem::remove(path / "actions.xml");
                std::filesystem::remove(path / "behaviors.xml");
                std::filesystem::remove(path);
            }
            catch (std::exception &ex) {
                std::cerr << "failed to delete mascot: " << path.string()
                    << ": " << ex.what() << std::endl;
            }
            reloadMascot(item->text());
        }
        refreshListWidget();
    }
}

std::unique_lock<std::mutex> ShijimaManager::acquireLock() {
    return std::unique_lock<std::mutex> { m_mutex };
}

void ShijimaManager::updateSandboxBackground() {
    if (m_sandboxWidget != nullptr) {
        m_sandboxWidget->setStyleSheet("#sandboxWindow { background-color: " +
            colorToString(m_sandboxBackground) + "; }");
    }
}

void ShijimaManager::buildToolbar() {
    QAction *action;
    QMenu *menu;
    QMenu *submenu;
    
    menu = menuBar()->addMenu("File");
    {
        action = menu->addAction("Import shimeji...");
        connect(action, &QAction::triggered, this, &ShijimaManager::importAction);

        action = menu->addAction("Show shimeji folder");
        connect(action, &QAction::triggered, [this](){
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_mascotsPath));
        });

        action = menu->addAction("Quit");
        connect(action, &QAction::triggered, this, &ShijimaManager::quitAction);
    }

    menu = menuBar()->addMenu("Edit");
    {
        action = menu->addAction("Delete shimeji", QKeySequence::StandardKey::Delete);
        connect(action, &QAction::triggered, this, &ShijimaManager::deleteAction);
    }

    menu = menuBar()->addMenu("Settings");
    {
        {
            static const QString key = "classicJavaPerformance";
            m_classicPerformanceMode = m_settings.value(key,
                QVariant::fromValue(false)).toBool();

            action = menu->addAction("Classic Shimeji-ee timing (40 ms)");
            action->setCheckable(true);
            action->setChecked(m_classicPerformanceMode);
            action->setToolTip("Use Shimeji-ee's original 40 ms logical update cycle, without Qt's four movement subticks.");
            connect(action, &QAction::triggered, [this](bool checked){
                m_classicPerformanceMode = checked;

                // Shimeji-ee advances each mascot once per 40 ms manager tick.
                // Qt normally interpolates that same 40 ms across four 10 ms
                // subticks; classic mode disables interpolation and runs one
                // complete simulation step every 40 ms instead.
                for (auto &env : m_env) {
                    env->subtick_count = m_classicPerformanceMode ? 1 :
                        SHIJIMAQT_SUBTICK_COUNT;
                }
                for (auto mascot : m_mascots) {
                    mascot->mascot().state->next_subtick = 0;
                }

                if (m_mascotTimer != -1) {
                    killTimer(m_mascotTimer);
                }
                const int tickInterval = m_classicPerformanceMode ? 40 :
                    (40 / SHIJIMAQT_SUBTICK_COUNT);
                m_mascotTimer = startTimer(tickInterval);
                m_settings.setValue(key, QVariant::fromValue(checked));
            });
        }

        {
            static const QString key = "multiplicationEnabled";
            action = menu->addAction("Enable multiplication");
            action->setCheckable(true);
            action->setChecked(m_multiplicationEnabled);
            for (auto &env : m_env) {
                env->allows_breeding = m_multiplicationEnabled;
            }
            connect(action, &QAction::triggered, [this](bool checked){
                m_multiplicationEnabled = checked;
                for (auto &env : m_env) {
                    env->allows_breeding = checked;
                }
                m_settings.setValue(key, QVariant::fromValue(checked));
            });
        }

        {
            action = menu->addAction("Maximum active clones...");
            connect(action, &QAction::triggered, [this]() {
                bool accepted = false;
                int value = QInputDialog::getInt(this, "Maximum active clones",
                    "Maximum number of active clones (0 = unlimited):",
                    m_maximumClones, 0, 9999, 1, &accepted);
                if (accepted) {
                    m_maximumClones = value;
                    m_settings.setValue("maximumClones", value);
                }
            });
        }

        {
            action = menu->addAction("Windowed mode");
            m_windowedModeAction = action;
            action->setCheckable(true);
            action->setChecked(false);
            connect(action, &QAction::triggered, [this](bool checked){
                setWindowedMode(checked);
            });
        }

        {
            static const QString key = "windowedModeBackground";

            QColor initial = m_settings.value(key, "#FF0000").toString();

            action = menu->addAction("Windowed mode background...");
            m_sandboxBackground = initial;
            updateSandboxBackground();
            connect(action, &QAction::triggered, [this](){
                QColorDialog dialog { this };
                dialog.setCurrentColor(m_sandboxBackground);
                int ret = dialog.exec();
                if (ret == 1) {
                    m_sandboxBackground = dialog.selectedColor();
                    m_settings.setValue(key, colorToString(dialog.selectedColor()));
                    updateSandboxBackground();
                }
            });
        }

        submenu = menu->addMenu("Scale");
        {
            static const QString key = "userScale";
            m_userScale = m_settings.value(key,
                QVariant::fromValue(1.0)).toDouble();
            
            auto makeScaleText = [](double scale){
                return QString::asprintf("%.3lfx", scale);
            };

            auto makeCustomActionText = [this, makeScaleText]() {
                return QString { "Custom... (" } +
                    makeScaleText(m_userScale) + ")";
            };
            QAction *customAction = submenu->addAction(makeCustomActionText());

            #define addPreset(scale) do { \
                action = submenu->addAction(#scale "x"); \
                action->setCheckable(true); \
                action->setChecked(std::fabs(m_userScale - scale) < 0.01); \
                connect(action, &QAction::triggered, [this, customAction, \
                    makeCustomActionText, action, submenu]() \
                { \
                    for (auto neighbour : submenu->actions()) { \
                        neighbour->setChecked(false); \
                    } \
                    m_userScale = scale; \
                    m_settings.setValue(key, QVariant::fromValue(scale)); \
                    action->setChecked(true); \
                    customAction->setText(makeCustomActionText()); \
                }); \
            } while (0)
            
            addPreset(0.25);
            addPreset(0.50);
            addPreset(0.75);
            addPreset(1.00);
            addPreset(1.25);
            addPreset(1.50);
            addPreset(1.75);
            addPreset(2.00);

            #undef addPreset

            connect(customAction, &QAction::triggered, [this,
                customAction, makeCustomActionText, submenu, makeScaleText]()
            {
                QDialog dialog { this };
                QFormLayout layout;
                dialog.setLayout(&layout);
                QSlider slider { Qt::Horizontal };
                QLabel label;
                QPushButton button;
                button.setText("Save");
                label.setMinimumWidth(80);
                slider.setMinimumWidth(300);
                layout.addRow(&label, &slider);
                layout.addRow(&button);
                label.setText(makeScaleText(m_userScale));
                slider.setMinimum(100);
                slider.setMaximum(10000);
                slider.setValue(static_cast<int>(m_userScale * 1000.0));
                connect(&slider, &QSlider::valueChanged,
                    [this, &label, makeScaleText](int value)
                {
                    m_userScale = value / 1000.0;
                    label.setText(makeScaleText(m_userScale));
                });
                connect(&button, &QPushButton::clicked,
                    [&dialog]()
                {
                    dialog.close();
                });
                dialog.exec();
                for (auto neighbour : submenu->actions()) {
                    //double value = neighbour->text().sliced(0, 4).toDouble();
                    //std::cout << std::fabs(m_userScale - value) << std::endl;
                    //neighbour->setChecked(std::fabs(m_userScale - value) < 0.01);
                    neighbour->setChecked(false);
                }
                customAction->setText(makeCustomActionText());
                m_settings.setValue(key, QVariant::fromValue(m_userScale));
            });
        }
    }

    menu = menuBar()->addMenu("Help");
    {
        action = menu->addAction("View Licenses");
        connect(action, &QAction::triggered, [this](){
            ShijimaLicensesDialog dialog { this };
            dialog.exec();
        });

        action = menu->addAction("Visit Shijima Homepage");
        connect(action, &QAction::triggered, [](){
            QDesktopServices::openUrl(QUrl { "https://getshijima.app" });
        });

        action = menu->addAction("Report Issue");
        connect(action, &QAction::triggered, [](){
            QDesktopServices::openUrl(QUrl { "https://github.com/pixelomer/Shijima-Qt/issues" });
        });
    }
}

void ShijimaManager::refreshListWidget() {
    //FIXME: refresh only changed items
    m_listWidget.clear();
    auto names = m_loadedMascots.keys();
    names.sort(Qt::CaseInsensitive);
    for (auto &name : names) {
        auto item = new QListWidgetItem;
        item->setText(name);
        item->setIcon(m_loadedMascots[name]->preview());
        m_listWidget.addItem(item);
    }
    m_listItemsToRefresh.clear();
}

void ShijimaManager::loadAllMascots() {
    QDirIterator iter { m_mascotsPath, QDir::Dirs | QDir::NoDotAndDotDot,
        QDirIterator::NoIteratorFlags };
    while (iter.hasNext()) {
        auto name = iter.nextFileInfo().fileName();
        if (!name.endsWith(".mascot") || name.length() <= 7) {
            continue;
        }
        reloadMascot(name.sliced(0, name.length() - 7));
    }
    refreshListWidget();
}

void ShijimaManager::reloadMascots(std::set<std::string> const& mascots) {
    for (auto &mascot : mascots) {
        reloadMascot(QString::fromStdString(mascot));
    }
    refreshListWidget();
}

std::set<std::string> ShijimaManager::import(QString const& path) noexcept {
    try {
        auto ar = shimejifinder::analyze(path.toStdString());
        ar->extract(m_mascotsPath.toStdString());
        return ar->shimejis();
    }
    catch (std::exception &ex) {
        std::cerr << "import failed: " << ex.what() << std::endl;
        return {};
    }
}

void ShijimaManager::importWithDialog(QList<QString> const& paths) {
    ForcedProgressDialog *dialog = new ForcedProgressDialog { this };
    dialog->setRange(0, 0);
    QPushButton *cancelButton = new QPushButton;
    cancelButton->setEnabled(false);
    cancelButton->setText("Cancel");
    dialog->setModal(true);
    dialog->setCancelButton(cancelButton);
    dialog->setLabelText("Importing shimeji...");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
    //hide();
    QtConcurrent::run([this, paths](){
        std::set<std::string> changed;
        for (auto &path : paths) {
            auto newChanged = import(path);
            changed.insert(newChanged.begin(), newChanged.end());
        }
        return changed;
    }).then([this, dialog](std::set<std::string> changed){
        dispatchToMainThread([this, changed, dialog](){
            reloadMascots(changed);
            this->show();
            dialog->close();
            QString msg;
            QMessageBox::Icon icon;
            if (changed.size() > 0) {
                msg = QString::fromStdString("Imported " + std::to_string(changed.size()) +
                    " mascot" + (changed.size() == 1 ? "" : "s") + ".");
                icon = QMessageBox::Icon::Information;
            }
            else {
                msg = "Could not import any mascots from the specified archive(s).";
                icon = QMessageBox::Icon::Warning;
            }
            QMessageBox msgBox { icon, "Import", msg,
                QMessageBox::StandardButton::Ok, this };
            msgBox.exec();
        });
    });
}

void ShijimaManager::showEvent(QShowEvent *event) {
    PlatformWidget::showEvent(event);
    if (!m_firstShow) {
        return;
    }
    m_firstShow = false;
    if (!m_importOnShowPath.isEmpty()) {
        QString path = m_importOnShowPath;
        m_importOnShowPath = {};
        importWithDialog({ path });
    }
    else {
        if (m_loadedMascots.size() == 1) {
            auto msgBox = new QMessageBox { this };
            msgBox->setText("Welcome to Shijima! Get started by dragging and dropping a "
                "shimeji archive to the manager window. You can also import archives "
                "by selecting File > Import.");
            msgBox->addButton(QMessageBox::StandardButton::Ok);
            msgBox->setAttribute(Qt::WA_DeleteOnClose);
            msgBox->show();
            QTimer::singleShot(0, msgBox, [this, msgBox]() {
                // Raise the manager together with its welcome dialog. Making
                // only the dialog topmost can leave the application behind
                // other windows while the owned dialog is displayed.
                this->showNormal();
                this->raise();
                this->activateWindow();
                msgBox->raise();
                msgBox->activateWindow();
                #if defined(_WIN32)
                HWND managerHwnd = reinterpret_cast<HWND>(this->winId());
                HWND dialogHwnd = reinterpret_cast<HWND>(msgBox->winId());
                if (managerHwnd != nullptr && IsWindow(managerHwnd) &&
                    dialogHwnd != nullptr && IsWindow(dialogHwnd)) {
                    ShowWindow(managerHwnd, SW_SHOWNORMAL);
                    SetWindowPos(managerHwnd, HWND_TOPMOST, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                    SetWindowPos(dialogHwnd, HWND_TOPMOST, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                    BringWindowToTop(managerHwnd);
                    BringWindowToTop(dialogHwnd);
                    SetForegroundWindow(managerHwnd);
                    SetForegroundWindow(dialogHwnd);
                    SetFocus(dialogHwnd);
                    QTimer::singleShot(700, msgBox, [managerHwnd, dialogHwnd]() {
                        // Remove the manager's topmost state first, otherwise
                        // it can end up above its owned welcome dialog.
                        if (IsWindow(managerHwnd)) {
                            SetWindowPos(managerHwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE |
                                SWP_NOOWNERZORDER);
                        }
                        if (IsWindow(dialogHwnd)) {
                            SetWindowPos(dialogHwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE |
                                SWP_NOOWNERZORDER);
                            BringWindowToTop(dialogHwnd);
                            SetForegroundWindow(dialogHwnd);
                            SetFocus(dialogHwnd);
                        }
                    });
                }
                #endif
            });
        }
    }
}

void ShijimaManager::importOnShow(QString const& path) {
    m_importOnShowPath = path;
}

void ShijimaManager::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void ShijimaManager::dropEvent(QDropEvent *event) {
    QList<QString> paths;
    for (auto &url : event->mimeData()->urls()) {
        paths.append(url.toLocalFile());
    }
    importWithDialog(paths);
}

void ShijimaManager::screenAdded(QScreen *screen) {
    if (!m_env.contains(screen)) {
        auto env = std::make_shared<shijima::mascot::environment>();
        env->allows_breeding = m_multiplicationEnabled;
        m_env[screen] = env;
        m_reverseEnv[env.get()] = screen;
        auto primary = QGuiApplication::primaryScreen();
        if (screen != primary && m_env.contains(primary)) {
            m_env[screen]->allows_breeding = m_env[primary]->allows_breeding;
        }
    }
}

void ShijimaManager::screenRemoved(QScreen *screen) {
    if (m_env.contains(screen) && screen != nullptr) {
        auto primary = QGuiApplication::primaryScreen();
        for (auto &mascot : m_mascots) {
            mascot->setEnv(m_env[primary]);
            mascot->mascot().reset_position();
        }
        m_reverseEnv.remove(m_env[primary].get());
        m_env.remove(screen);
    }
}

ShijimaManager::~ShijimaManager() {
    disconnect(qApp, &QGuiApplication::screenAdded,
        this, &ShijimaManager::screenAdded);
    disconnect(qApp, &QGuiApplication::screenRemoved,
        this, &ShijimaManager::screenRemoved);
}

void ShijimaManager::onTickSync(std::function<void(ShijimaManager *)> callback) {
    auto lock = acquireLock();
    if (m_shutdownInProgress) {
        return;
    }
    m_hasTickCallbacks = true;
    m_tickCallbacks.push_back(callback);
    m_tickCallbackCompletion.wait(lock);
}

void ShijimaManager::setWindowedMode(bool windowedMode) {
    if (!!this->windowedMode() == !!windowedMode) {
        // no change
        return;
    }
    m_windowedModeAction->setChecked(windowedMode);
    for (auto mascot : m_mascots) {
        mascot->close();
        mascot->setParent(nullptr);
    }
    if (windowedMode) {
        QWidget *parent;
        #if defined(_WIN32)
            parent = nullptr;
        #else
            parent = this;
        #endif
        m_sandboxWidget = new QWidget { parent, Qt::Window };
        m_sandboxWidget->setAttribute(Qt::WA_StyledBackground, true);
        m_sandboxWidget->resize(640, 480);
        m_sandboxWidget->setObjectName("sandboxWindow");
        m_sandboxWidget->show();
        updateSandboxBackground();
    }
    else {
        m_sandboxWidget->close();
        delete m_sandboxWidget;
        m_sandboxWidget = nullptr;
    }
    updateEnvironment();

    std::shared_ptr<shijima::mascot::environment> env;
    if (windowedMode) {
        env = m_env[nullptr];
    }
    else {
        env = m_env[mascotScreen()];
    }
    for (auto &mascot : m_mascots) {
        bool inspectorWasVisible = mascot->inspectorVisible();
        auto newMascot = new ShijimaWidget(*mascot, windowedMode,
            mascotParent());
        newMascot->setEnv(env);
        delete mascot;
        mascot = newMascot;
        m_mascotsById[mascot->mascotId()] = mascot;
        mascot->mascot().reset_position();
        mascot->show();
        if (inspectorWasVisible) {
            mascot->showInspector();
        }
    }
}

ShijimaManager::ShijimaManager(QWidget *parent):
    PlatformWidget(parent, PlatformWidget::ShowOnAllDesktops),
    m_sandboxWidget(nullptr),
    m_settings("pixelomer", "Shijima-Qt"),
    m_idCounter(0), m_httpApi(this),
    m_hasTickCallbacks(false)
{
    m_multiplicationEnabled = m_settings.value("multiplicationEnabled",
        QVariant::fromValue(true)).toBool();
    m_maximumClones = m_settings.value("maximumClones", 10).toInt();

    for (auto screen : QGuiApplication::screens()) {
        screenAdded(screen);
    }
    screenAdded(nullptr);

    connect(qApp, &QGuiApplication::screenAdded,
        this, &ShijimaManager::screenAdded);
    connect(qApp, &QGuiApplication::screenRemoved,
        this, &ShijimaManager::screenRemoved);

    QString dataPath = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QString mascotsPath = QDir::cleanPath(dataPath + QDir::separator() + "mascots");
    QDir mascotsDir(mascotsPath);
    if (!mascotsDir.exists()) {
        mascotsDir.mkpath(mascotsPath);
    }
    if (QFile readme { mascotsDir.absoluteFilePath("README.txt") };
        readme.open(QFile::WriteOnly | QFile::NewOnly | QFile::Text))
    {
        readme.write(""
"Manually importing shimeji by copying its contents into this folder may\n"
"cause problems. You should use the import dialog in Shijima-Qt unless you\n"
"have a good reason not to.\n"
        );
        readme.close();
    }
    m_mascotsPath = mascotsPath;
    std::cout << "Mascots path: " << m_mascotsPath.toStdString() << std::endl;
    
    loadDefaultMascot();
    loadAllMascots();
    setAcceptDrops(true);

    m_classicPerformanceMode = m_settings.value("classicJavaPerformance",
        QVariant::fromValue(false)).toBool();
    m_mascotTimer = startTimer(m_classicPerformanceMode ? 40 :
        (40 / SHIJIMAQT_SUBTICK_COUNT));
    if (m_windowObserver.tickFrequency() > 0) {
        m_windowObserverTimer = startTimer(m_windowObserver.tickFrequency());
    }
    setWindowFlags((windowFlags() | Qt::CustomizeWindowHint | Qt::MaximizeUsingFullscreenGeometryHint |
        Qt::WindowMinimizeButtonHint) & ~Qt::WindowMaximizeButtonHint);
    setManagerVisible(true);

    connect(&m_listWidget, &QListWidget::itemDoubleClicked,
        this, &ShijimaManager::itemDoubleClicked);
    m_listWidget.setIconSize({ 64, 64 });
    m_listWidget.installEventFilter(this);
    m_listWidget.setSelectionMode(QListWidget::ExtendedSelection);
    setCentralWidget(&m_listWidget);
    buildToolbar();

    m_httpApi.start("127.0.0.1", 32456);
}

void ShijimaManager::itemDoubleClicked(QListWidgetItem *qItem) {
    spawn(qItem->text().toStdString());
}

void ShijimaManager::closeEvent(QCloseEvent *event) {
    #if !defined(__APPLE__)
    if (!m_allowClose) {
        #if defined(_WIN32)
        if (m_mascots.size() == 0) {
            QMessageBox msgBox { this };
            msgBox.setWindowTitle("Close Shijima-Qt");
            msgBox.setIcon(QMessageBox::Icon::Question);
            msgBox.setStandardButtons(QMessageBox::StandardButton::Yes |
                QMessageBox::StandardButton::No);
            msgBox.setText("Do you want to close Shijima-Qt?");
            if (msgBox.exec() == QMessageBox::StandardButton::Yes) {
                m_allowClose = true;
                event->accept();
                beginShutdown();
            }
            else {
                event->ignore();
            }
        }
        else {
            setManagerVisible(false);
            event->ignore();
        }
        #else
        askClose();
        event->ignore();
        #endif
        return;
    }
    event->accept();
    beginShutdown();
    #else
    event->ignore();
    setManagerVisible(false);
    #endif
}

void ShijimaManager::timerEvent(QTimerEvent *event) {
    int timerId = event->timerId();
    if (timerId == m_mascotTimer) {
        tick();
    }
    else if (timerId == m_windowObserverTimer) {
        m_windowObserver.tick();
    }
}

void ShijimaManager::updateEnvironment(QScreen *screen) {
    if (!m_env.contains(screen)) {
        return;
    }
    auto &env = m_env[screen];
    QRect geometry, available;
    QPoint cursor;
    if (screen == nullptr) {
        if (m_sandboxWidget != nullptr) {
            geometry = m_sandboxWidget->geometry();
            cursor = m_sandboxWidget->cursor().pos() - geometry.topLeft();
            geometry.setCoords(0, 0, geometry.width(), geometry.height());
            available = geometry;
        }
        else {
            std::cerr << "warning: sandboxWidget is not initialized" << std::endl;
        }
    }
    else {
        cursor = QCursor::pos();
        geometry = screen->geometry();
        available = screen->availableGeometry();
    }
    // QScreen::availableGeometry() excludes the taskbar/dock. QRect::bottom()
    // uses inclusive coordinates, so the difference gives the reserved edge.
    int taskbarHeight = geometry.bottom() - available.bottom();
    int statusBarHeight = available.top() - geometry.top();
    if (taskbarHeight < 0) {
        taskbarHeight = 0;
    }
    if (statusBarHeight < 0) {
        statusBarHeight = 0;
    }
    // QRect::right()/bottom() are inclusive pixel indices. Shimeji-ee's
    // geometry uses exclusive right/bottom coordinates, so add one pixel
    // when converting Qt screen rectangles into mascot border coordinates.
    const double screenRight = (double)geometry.right() + 1.0;
    const double screenBottom = (double)geometry.bottom() + 1.0;
    const double floorY = screenBottom - taskbarHeight;
    env->screen = { (double)geometry.top() + statusBarHeight,
        screenRight, screenBottom, (double)geometry.left() };
    env->floor = { floorY, (double)geometry.left(), screenRight };
    env->work_area = { (double)geometry.top() + statusBarHeight,
        screenRight, floorY, (double)geometry.left() };
    env->ceiling = { (double)geometry.top(), (double)geometry.left(),
        screenRight };
    if (!windowedMode() && m_currentWindow.available)
    {
        double windowLeft = m_currentWindow.x;
        double windowTop = m_currentWindow.y;
        double windowRight = windowLeft + m_currentWindow.width;
        double windowBottom = windowTop + m_currentWindow.height;
        bool intersectsScreen =
            windowRight > geometry.left() &&
            windowLeft < geometry.right() + 1 &&
            windowBottom > geometry.top() &&
            windowTop < geometry.bottom() + 1;

        // Shimeji-ee keeps the complete visible window region as its active
        // area, but marks it unavailable once it leaves the screen entirely.
        if (intersectsScreen) {
            env->active_ie = { windowTop, windowRight, windowBottom, windowLeft };
            if (m_previousWindow.available &&
                m_previousWindow.uid == m_currentWindow.uid)
            {
                env->active_ie.dy = m_currentWindow.y - m_previousWindow.y;
                if (env->active_ie.dy == 0) {
                    env->active_ie.dy = m_currentWindow.height -
                        m_previousWindow.height;
                }
                env->active_ie.dx = m_currentWindow.x - m_previousWindow.x;
                if (env->active_ie.dx == 0) {
                    env->active_ie.dx = m_currentWindow.width -
                        m_previousWindow.width;
                }
            }
        }
        else {
            env->active_ie = { -50, -50, -50, -50 };
        }
    }
    else {
        env->active_ie = { -50, -50, -50, -50 };
    }
#if defined(_WIN32)
    env->move_active_window = {};
    if (!windowedMode() && m_currentWindow.available &&
        m_currentWindow.native_handle != 0)
    {
        HWND hwnd = reinterpret_cast<HWND>(m_currentWindow.native_handle);
        double environmentScale = 1.0 / std::sqrt(m_userScale);
        env->move_active_window = [this, hwnd, environmentScale](double x, double y) {
            if (!IsWindow(hwnd) || !IsWindowVisible(hwnd) ||
                IsIconic(hwnd) || IsZoomed(hwnd)) {
                return false;
            }

            RECT outerRect {};
            if (!GetWindowRect(hwnd, &outerRect)) {
                return false;
            }

            // Shimeji-ee moves the visible window region, not the outer
            // non-client frame. GetWindowRgn supplies the visible-region
            // offset relative to the window's outer rectangle.
            RECT regionRect {};
            HRGN region = CreateRectRgn(0, 0, 0, 0);
            bool hasRegion = false;
            if (region != nullptr) {
                int regionType = GetWindowRgn(hwnd, region);
                hasRegion = regionType != ERROR &&
                    GetRgnBox(region, &regionRect) != ERROR;
                DeleteObject(region);
            }
            if (!hasRegion) {
                regionRect.left = 0;
                regionRect.top = 0;
                regionRect.right = outerRect.right - outerRect.left;
                regionRect.bottom = outerRect.bottom - outerRect.top;
            }

            UINT dpi = GetDpiForWindow(hwnd);
            double scaleRatio = (dpi == 0) ? 1.0 : 96.0 / dpi;
            // Convert the requested visible-region position from the
            // mascot's scaled coordinates to the window's native DPI space.
            int visibleX = (int)std::lround(
                x / environmentScale / scaleRatio);
            int visibleY = (int)std::lround(
                y / environmentScale / scaleRatio);
            int targetX = visibleX - regionRect.left;
            int targetY = visibleY - regionRect.top;

            // MoveWindow preserves the outer size while keeping the custom
            // region offset aligned, matching Shimeji-ee's moveIE routine.
            int width = outerRect.right - outerRect.left;
            int height = outerRect.bottom - outerRect.top;
            if (!MoveWindow(hwnd, targetX, targetY, width, height, TRUE)) {
                return false;
            }

            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            m_movedWindows[reinterpret_cast<std::uintptr_t>(hwnd)] =
                static_cast<long>(pid);
            return true;
        };
    }
#else
    env->move_active_window = {};
#endif
    int x = cursor.x(), y = cursor.y();
    env->cursor = { (double)x, (double)y, x - env->cursor.x, y - env->cursor.y };
    env->subtick_count = m_classicPerformanceMode ? 1 :
        SHIJIMAQT_SUBTICK_COUNT;
    m_previousWindow = m_currentWindow;

    env->set_scale(1.0 / std::sqrt(m_userScale));
}

void ShijimaManager::updateEnvironment() {
    // Keep the last external application window while its context menu is open.
    // This prevents the popup HWND from making every other mascot lose its floor.
    if (!m_contextMenuVisible) {
        m_currentWindow = m_windowObserver.getActiveWindow();
    }
    if (windowedMode()) {
        updateEnvironment(nullptr);
    }
    else {
        for (auto screen : QGuiApplication::screens()) {
            updateEnvironment(screen);
        }
    }
}

void ShijimaManager::askClose() {
    setManagerVisible(true);
    QMessageBox msgBox { this };
    msgBox.setWindowTitle("Close Shijima-Qt");
    msgBox.setIcon(QMessageBox::Icon::Question);
    msgBox.setStandardButtons(QMessageBox::StandardButton::Yes |
        QMessageBox::StandardButton::No);
    msgBox.setText("Do you want to close Shijima-Qt?");
    int ret = msgBox.exec();
    if (ret == QMessageBox::Button::Yes) {
        #if defined(__APPLE__)
        QCoreApplication::quit();
        #else
        m_allowClose = true;
        close();
        #endif
    }
}

void ShijimaManager::setContextMenuVisible(bool visible) {
    m_contextMenuVisible = visible;
}

void ShijimaManager::setManagerVisible(bool visible) {
    #if !defined(__APPLE__)
    auto screen = QGuiApplication::primaryScreen();
    auto geometry = screen->availableGeometry();
    if (!m_wasVisible && visible) {
        setMinimumSize(480, 320);
        setMaximumSize(999999, 999999);
        move(geometry.center().x() - 240, geometry.center().y() - 160);
        m_wasVisible = true;
    }
    else if (m_wasVisible && !visible) {
        setFixedSize(1, 1);
        move(geometry.width() * 10, geometry.height() * 10);
        clearFocus();
        m_wasVisible = false;
    }

    if (visible) {
        // The context menu can still own the foreground when its action is
        // triggered. Defer activation until Qt has closed that menu.
        showNormal();
        show();
        QTimer::singleShot(80, this, [this]() {
            if (!m_wasVisible) {
                return;
            }
            showNormal();
            show();
            raise();
            activateWindow();
            #if defined(_WIN32)
            HWND hwnd = reinterpret_cast<HWND>(winId());
            if (hwnd != nullptr && IsWindow(hwnd)) {
                ShowWindow(hwnd, SW_SHOWNORMAL);
                SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                BringWindowToTop(hwnd);
                SetForegroundWindow(hwnd);
                SetFocus(hwnd);
            }
            #endif
        });
    }
    #else
    if (visible) {
        show();
        m_wasVisible = true;
    }
    else if (m_mascots.size() == 0) {
        askClose();
    }
    else {
        hide();
        m_wasVisible = false;
    }
    #endif
}

bool ShijimaManager::windowedMode() {
    return m_sandboxWidget != nullptr;
}

QWidget *ShijimaManager::mascotParent() {
    if (windowedMode()) {
        return m_sandboxWidget;
    }
    else {
        return this;
    }
}

void ShijimaManager::tick() {
    if (m_hasTickCallbacks) {
        auto lock = acquireLock();
        for (auto &callback : m_tickCallbacks) {
            callback(this);
        }
        m_tickCallbacks.clear();
        m_hasTickCallbacks = false;
        m_tickCallbackCompletion.notify_all();
    }

    if (m_sandboxWidget != nullptr && !m_sandboxWidget->isVisible()) {
        setWindowedMode(false);
        #if !defined(__APPLE__)
        if (m_mascots.size() == 0) {
            setManagerVisible(true);
        }
        #endif
    }

    #if !defined(__APPLE__)
    if (isMinimized()) {
        setWindowState(windowState() & ~Qt::WindowMinimized);
        setManagerVisible(!m_wasVisible);
    }
    else if (isMaximized()) {
        setManagerVisible(true);
    }
    #endif

    if (m_mascots.size() == 0) {
        #if !defined(__APPLE__)
        if (isMinimized() || !m_wasVisible || !isVisible()) {
            setWindowState(windowState() & ~Qt::WindowMinimized);
            setManagerVisible(true);
            showNormal();
            show();
            raise();
            activateWindow();
        }
        #endif
        return;
    }

    updateEnvironment();

#if defined(_WIN32)
    // Keep mascots above ordinary application windows. The context menu is
    // a separate native topmost popup and owns the front position while open.
    if (!windowedMode() && !m_contextMenuVisible) {
        HWND foreground = GetForegroundWindow();
        auto foregroundHandle = reinterpret_cast<std::uintptr_t>(foreground);
        if (foregroundHandle != 0 && foregroundHandle != m_lastForegroundWindow) {
            m_lastForegroundWindow = foregroundHandle;
            for (auto iter = m_mascots.rbegin(); iter != m_mascots.rend(); ++iter) {
                ShijimaWidget *shimeji = *iter;
                if (shimeji == nullptr || !shimeji->isVisible()) continue;
                HWND hwnd = reinterpret_cast<HWND>(shimeji->winId());
                if (hwnd != nullptr && IsWindow(hwnd)) {
                    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE |
                        SWP_NOOWNERZORDER | SWP_NOSENDCHANGING);
                }
            }
        }
    }
#endif


    for (auto iter = m_mascots.end(); iter != m_mascots.begin(); ) {
        --iter;
        ShijimaWidget *shimeji = *iter;
        if (!shimeji->isVisible()) {
            int mascotId = shimeji->mascotId();
            delete shimeji;
            auto erasePos = iter;
            ++iter;
            m_mascots.erase(erasePos);
            m_mascotsById.erase(mascotId);
            continue;
        }
        shimeji->tick();
        auto &mascot = shimeji->mascot();
        auto &breedRequest = mascot.state->breed_request;
        if (mascot.state->dragging && !windowedMode()) {
            auto oldScreen = m_reverseEnv[mascot.state->env.get()];
            auto newScreen = QGuiApplication::screenAt(QPoint {
                (int)mascot.state->anchor.x, (int)mascot.state->anchor.y });
            if (newScreen != nullptr && oldScreen != newScreen) {
                mascot.state->env = m_env[newScreen];
            }
        }
        if (breedRequest.available) {
            int activeCloneCount = 0;
            for (auto current : m_mascots) {
                if (current->isClone()) {
                    ++activeCloneCount;
                }
            }
            const bool underCloneLimit = m_maximumClones == 0 ||
                activeCloneCount < m_maximumClones;

            if (m_multiplicationEnabled && shimeji->cloningAllowed() &&
                underCloneLimit) {
                if (breedRequest.name == "") {
                    breedRequest.name = shimeji->mascotName().toStdString();
                }
                // only consider the last path component
                breedRequest.name = breedRequest.name.substr(breedRequest.name.rfind('\\')+1);
                breedRequest.name = breedRequest.name.substr(breedRequest.name.rfind('/')+1);
                std::optional<shijima::mascot::factory::product> product;
                try {
                    product = m_factory.spawn(breedRequest);
                }
                catch (std::exception &ex) {
                    std::cerr << "couldn't fulfill breed request for "
                        << breedRequest.name << std::endl;
                    std::cerr << ex.what() << std::endl;
                }
                if (product.has_value()) {
                    ShijimaWidget *child = new ShijimaWidget(
                        m_loadedMascots[QString::fromStdString(breedRequest.name)],
                        std::move(product->manager), m_idCounter++,
                        windowedMode(), mascotParent());
                    child->setEnv(shimeji->env());
                    child->setClone(true);
                    child->show();
#if defined(_WIN32)
                    // A newly bred mascot is created after the foreground-window
                    // change check above. Put its native window in the topmost band
                    // immediately instead of waiting for the user to switch focus.
                    if (!windowedMode()) {
                        HWND childHwnd = reinterpret_cast<HWND>(child->winId());
                        if (childHwnd != nullptr && IsWindow(childHwnd)) {
                            SetWindowPos(childHwnd, HWND_TOPMOST, 0, 0, 0, 0,
                                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE |
                                SWP_NOOWNERZORDER | SWP_NOSENDCHANGING);
                        }
                    }
#endif
                    m_mascots.push_back(child);
                    m_mascotsById[child->mascotId()] = child;
                }
            }
            breedRequest.available = false;
        }
    }
    
    for (auto &env : m_env) {
        env->reset_scale();
    }

    if (m_mascots.size() == 0) {
        // Bring the manager back when the last shimeji disappears.
        setWindowState(windowState() & ~Qt::WindowMinimized);
        setManagerVisible(true);
        showNormal();
        show();
        raise();
        activateWindow();
    }
}

ShijimaWidget *ShijimaManager::hitTest(QPoint const& screenPos) {
    for (auto mascot : m_mascots) {
        QPoint localPos = { screenPos.x() - mascot->x(),
            screenPos.y() - mascot->y() };
        if (mascot->pointInside(localPos)) {
            return mascot;
        }
    }
    return nullptr;
}

QScreen *ShijimaManager::mascotScreen() {
    QScreen *screen;
    if (windowedMode()) {
        screen = nullptr;
    }
    else {
        screen = this->screen();
        if (screen == nullptr) {
            screen = qApp->primaryScreen();
        }
    }
    return screen;
}

ShijimaWidget *ShijimaManager::spawn(std::string const& name) {
    QScreen *screen = mascotScreen();
    updateEnvironment(screen);
    auto &env = m_env[screen];
    auto product = m_factory.spawn(name, {});
    product.manager->state->env = env;
    auto &screenBounds = env->screen;
    product.manager->state->anchor = {
        screenBounds.left + env->random((int)screenBounds.width()),
        screenBounds.top - 256
    };
    product.manager->next_behavior("Fall");
    ShijimaWidget *shimeji = new ShijimaWidget(
        m_loadedMascots[QString::fromStdString(name)],
        std::move(product.manager), m_idCounter++,
        windowedMode(), mascotParent());
    shimeji->show();
    m_mascots.push_back(shimeji);
    m_mascotsById[shimeji->mascotId()] = shimeji;
    env->reset_scale();
    return shimeji;
}

bool ShijimaManager::eventFilter(QObject *obj, QEvent *event) {
    if (event->type() == QEvent::KeyPress) {
        QKeyEvent *keyEvent = static_cast<QKeyEvent *>(event);
        auto key = keyEvent->key();
        if (key == Qt::Key::Key_Return || key == Qt::Key::Key_Enter) {
            for (auto item : m_listWidget.selectedItems()) {
                itemDoubleClicked(item);
            }
            return true;
        }
    }
    return QMainWindow::eventFilter(obj, event);
}

void ShijimaManager::spawnClicked() {
    auto &allTemplates = m_factory.get_all_templates();
    int target = QRandomGenerator::global()->bounded((int)allTemplates.size());
    int i = 0;
    for (auto &pair : allTemplates) {
        if (i++ != target) continue;
        std::cout << "Spawning: " << pair.first << std::endl;
        spawn(pair.first);
        break;
    }
}