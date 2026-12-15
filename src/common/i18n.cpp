#include "i18n.h"
#include <atomic>

namespace opendm {

static std::atomic<int> g_lang{static_cast<int>(Lang::En)};

void set_language(Lang lang) {
    g_lang.store(static_cast<int>(lang), std::memory_order_relaxed);
}

void set_language_code(const std::string& code) {
    set_language(code == "vi" ? Lang::Vi : Lang::En);
}

Lang current_language() {
    return g_lang.load(std::memory_order_relaxed) == static_cast<int>(Lang::Vi)
        ? Lang::Vi
        : Lang::En;
}

const char* current_language_code() {
    return current_language() == Lang::Vi ? "vi" : "en";
}

const char* tr(const char* en, const char* vi) {
    if (current_language() == Lang::Vi && vi && *vi) {
        return vi;
    }
    return en ? en : "";
}

const char* status_to_localized_string(DownloadStatus s) {
    switch (s) {
        case DownloadStatus::Queued:      return tr("Queued", "Đang chờ");
        case DownloadStatus::Probing:     return tr("Connecting...", "Đang kết nối...");
        case DownloadStatus::Downloading: return tr("Downloading", "Đang tải");
        case DownloadStatus::Paused:      return tr("Paused", "Tạm dừng");
        case DownloadStatus::Completed:   return tr("Complete", "Hoàn tất");
        case DownloadStatus::Error:       return tr("Error", "Lỗi");
        case DownloadStatus::Stopped:     return tr("Stopped", "Đã dừng");
        default:                          return tr("Unknown", "Không rõ");
    }
}

std::string category_to_localized_label(const std::string& internal_key) {
    if (current_language() != Lang::Vi) {
        return internal_key;
    }
    if (internal_key == "All Downloads") return "Tất cả tải xuống";
    if (internal_key == "Compressed")    return "Tệp nén";
    if (internal_key == "Documents")     return "Tài liệu";
    if (internal_key == "Music")         return "Âm nhạc";
    if (internal_key == "Programs")      return "Chương trình";
    if (internal_key == "Video")         return "Video";
    if (internal_key == "Other")         return "Khác";
    if (internal_key == "Finished")      return "Đã hoàn thành";
    if (internal_key == "Unfinished")    return "Chưa hoàn thành";
    if (internal_key == "Queues")        return "Hàng đợi";
    if (internal_key == "Main Queue" || internal_key == "Main Download Queue") return "Hàng đợi tải chính";
    if (internal_key == "Synchronization Queue") return "Hàng đợi đồng bộ";
    return internal_key;
}

} // namespace opendm
