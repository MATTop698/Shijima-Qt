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

#include "ShijimaContextMenu.hpp"
#include "ShijimaWidget.hpp"
#include "ShijimaManager.hpp"

ShijimaContextMenu::ShijimaContextMenu(ShijimaWidget *parent)
    : QMenu("Context menu", nullptr), m_shijimaParent(parent)
{
    // Keep the context menu as a heavyweight native popup.
    setWindowFlag(Qt::Window, true);
    setAttribute(Qt::WA_NativeWindow, true);
    QAction *action;

    // Restore windows moved by Shimeji-ee-style window throwing.
    action = addAction("Restore windows");
    connect(action, &QAction::triggered, [](){
        ShijimaManager::defaultManager()->restoreWindows();
    });

    addSeparator();

    // Behaviors menu   
    {
        std::vector<std::string> behaviors;
        auto &list = parent->m_mascot->initial_behavior_list();
        auto flat = list.flatten_unconditional();
        for (auto &behavior : flat) {
            // ChaseMouse is intentionally hidden from automatic behavior selection,
            // but should remain available as a manual option in the Behaviors menu.
            if (!behavior->hidden || behavior->name == "ChaseMouse") {
                behaviors.push_back(behavior->name);
            }
        }
        auto behaviorsMenu = addMenu("Behaviors");
        for (std::string &behavior : behaviors) {
            action = behaviorsMenu->addAction(QString::fromStdString(behavior));
            connect(action, &QAction::triggered, [this, behavior](){
                shijimaParent()->m_mascot->next_behavior(behavior);
            });
        }
    }

    // Show manager
    action = addAction("Show manager");
    connect(action, &QAction::triggered, [](){
        ShijimaManager::defaultManager()->setManagerVisible(true);
    });

    // Inspect
    action = addAction("Inspect");
    connect(action, &QAction::triggered, [this](){
        shijimaParent()->showInspector();
    });

    // Pause checkbox
    action = addAction("Pause");
    action->setCheckable(true);
    action->setChecked(parent->m_paused);
    connect(action, &QAction::triggered, [this](bool checked){
        shijimaParent()->m_paused = checked;
    });

    // Call another
    action = addAction("Call another");
    connect(action, &QAction::triggered, [this](){
        ShijimaManager::defaultManager()->spawn(this->shijimaParent()->mascotName()
            .toStdString());
    });

    // Per-instance multiplication permission. Hidden when global multiplication
    // is disabled in the Manager.
    if (ShijimaManager::defaultManager()->multiplicationEnabled()) {
        action = addAction("Allow this Shimeji to clone");
        action->setCheckable(true);
        action->setChecked(parent->cloningAllowed());
        connect(action, &QAction::toggled, [this](bool checked) {
            if (shijimaParent() != nullptr) {
                shijimaParent()->setCloningAllowed(checked);
            }
        });
    }

    // Dismiss all other mascots belonging to this species, keeping this one.
    action = addAction("Dismiss Others");
    connect(action, &QAction::triggered, [this](){
        ShijimaManager::defaultManager()->killAllButOneOfSameSpecies(
            this->shijimaParent());
    });

    // Dismiss all but one
    action = addAction("Dismiss all but one");
    connect(action, &QAction::triggered, [this](){
        ShijimaManager::defaultManager()->killAllButOne(this->shijimaParent());
    });

    // Dismiss all
    action = addAction("Dismiss all");
    connect(action, &QAction::triggered, [](){
        ShijimaManager::defaultManager()->killAll();
    });

    // Dismiss
    action = addAction("Dismiss");
    connect(action, &QAction::triggered, parent, &ShijimaWidget::closeAction);
}

void ShijimaContextMenu::closeEvent(QCloseEvent *event) {
    if (shijimaParent() != nullptr) {
        shijimaParent()->contextMenuClosed(event);
    }
    QMenu::closeEvent(event);
}

/*
ShijimaContextMenu::~ShijimaContextMenu() {
    auto allActions = actions();
    for (QAction *action : allActions) {
        removeAction(action);
        delete action;
    }
}
*/