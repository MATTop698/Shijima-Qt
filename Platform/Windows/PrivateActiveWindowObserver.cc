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

#include "PrivateActiveWindowObserver.hpp"
#include <windows.h>
#include <process.h>
#include <string>

namespace Platform {

namespace {

RECT getWindowRegion(HWND hwnd, RECT const& windowRect) {
    RECT regionRect {};
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    if (region != nullptr) {
        int regionType = GetWindowRgn(hwnd, region);
        if (regionType != ERROR && GetRgnBox(region, &regionRect) != ERROR) {
            DeleteObject(region);
            return regionRect;
        }
        DeleteObject(region);
    }

    // Windows without a custom region use their complete outer rectangle.
    regionRect.left = 0;
    regionRect.top = 0;
    regionRect.right = windowRect.right - windowRect.left;
    regionRect.bottom = windowRect.bottom - windowRect.top;
    return regionRect;
}

ActiveWindow makeActiveWindow(HWND hwnd) {
    DWORD pid = 0;
    if (GetWindowThreadProcessId(hwnd, &pid) == 0 ||
        static_cast<long>(pid) == _getpid()) {
        return {};
    }

    int titleLength = GetWindowTextLengthW(hwnd);
    if (titleLength <= 0) {
        return {};
    }

    RECT outerRect {};
    if (!GetWindowRect(hwnd, &outerRect) ||
        outerRect.right <= outerRect.left ||
        outerRect.bottom <= outerRect.top) {
        return {};
    }

    // Shimeji-ee tracks the visible window region, not the outer frame.
    RECT regionRect = getWindowRegion(hwnd, outerRect);
    UINT dpi = GetDpiForWindow(hwnd);
    double scaleRatio = (dpi == 0) ? 1.0 : 96.0 / dpi;

    QString uid = QString::fromStdString(std::to_string(pid) + "-" +
        std::to_string(reinterpret_cast<std::uintptr_t>(hwnd)));

    return {
        uid,
        static_cast<long>(pid),
        (outerRect.left + regionRect.left) * scaleRatio,
        (outerRect.top + regionRect.top) * scaleRatio,
        (regionRect.right - regionRect.left) * scaleRatio,
        (regionRect.bottom - regionRect.top) * scaleRatio,
        reinterpret_cast<std::uintptr_t>(hwnd)
    };
}

}

PrivateActiveWindowObserver::PrivateActiveWindowObserver() {}

ActiveWindow PrivateActiveWindowObserver::getActiveWindow() {
    // Only interact with the application the user is actually working in.
    // Walking the complete z-order makes mascots attach to inactive windows
    // behind the foreground application (for example, other open programs).
    HWND hwnd = GetForegroundWindow();
    if (hwnd == nullptr || !IsWindow(hwnd) || !IsWindowVisible(hwnd) ||
        IsIconic(hwnd) || IsZoomed(hwnd)) {
        return m_activeWindow = {};
    }

    DWORD pid = 0;
    if (GetWindowThreadProcessId(hwnd, &pid) == 0 ||
        static_cast<long>(pid) == _getpid()) {
        return m_activeWindow = {};
    }

    return m_activeWindow = makeActiveWindow(hwnd);
}

}
