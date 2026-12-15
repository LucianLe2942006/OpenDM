#pragma once

#include "types.h"
#include <string>

namespace opendm {

std::string compute_file_hash(const std::wstring& path, HashAlgo algo, std::string* err = nullptr);

} // namespace opendm
