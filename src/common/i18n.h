#pragma once

#include "types.h"
#include <string>

namespace opendm {

enum class Lang : int {
    En = 0,
    Vi = 1
};

void set_language(Lang lang);
void set_language_code(const std::string& code);
Lang current_language();
const char* current_language_code();

const char* tr(const char* en, const char* vi);
const char* status_to_localized_string(DownloadStatus s);
std::string category_to_localized_label(const std::string& internal_key);

} // namespace opendm
