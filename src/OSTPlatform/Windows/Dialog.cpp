#include "include/Dialog.h"
#include "include/Encoding.h"

#include <windows.h>

namespace OSTPlatform::Dialog {

void ShowWarning(std::string title, std::string message) {
    const std::wstring wTitle = Encoding::Utf8ToWide(title);
    const std::wstring wMessage = Encoding::Utf8ToWide(message);
    MessageBoxW(nullptr, wMessage.c_str(), wTitle.c_str(), MB_OK | MB_ICONWARNING | MB_TOPMOST);
}

void ShowInfo(std::string title, std::string message) {
    const std::wstring wTitle = Encoding::Utf8ToWide(title);
    const std::wstring wMessage = Encoding::Utf8ToWide(message);
    MessageBoxW(nullptr, wMessage.c_str(), wTitle.c_str(), MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
}

bool ShowConfirm(std::string title, std::string message) {
    const std::wstring wTitle = Encoding::Utf8ToWide(title);
    const std::wstring wMessage = Encoding::Utf8ToWide(message);
    return MessageBoxW(nullptr, wMessage.c_str(), wTitle.c_str(),
                       MB_YESNO | MB_ICONINFORMATION | MB_TOPMOST) == IDYES;
}

} // namespace OSTPlatform::Dialog
