#include "hash.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <vector>

namespace opendm {

std::string compute_file_hash(const std::wstring& path, HashAlgo algo, std::string* err) {
    LPCWSTR alg_id = BCRYPT_SHA256_ALGORITHM;
    switch (algo) {
        case HashAlgo::MD5:    alg_id = BCRYPT_MD5_ALGORITHM; break;
        case HashAlgo::SHA1:   alg_id = BCRYPT_SHA1_ALGORITHM; break;
        case HashAlgo::SHA256: alg_id = BCRYPT_SHA256_ALGORITHM; break;
    }

    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        if (err) *err = "Failed to open file for hashing (error " + std::to_string(GetLastError()) + ")";
        return {};
    }

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    DWORD hash_obj_size = 0;
    DWORD hash_len = 0;
    DWORD cb = 0;
    std::string hex;

    NTSTATUS st = BCryptOpenAlgorithmProvider(&hAlg, alg_id, nullptr, 0);
    if (st < 0) {
        if (err) *err = "BCryptOpenAlgorithmProvider failed";
        CloseHandle(hFile);
        return {};
    }

    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&hash_obj_size), sizeof(DWORD), &cb, 0) < 0 ||
        BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hash_len), sizeof(DWORD), &cb, 0) < 0) {
        if (err) *err = "BCryptGetProperty failed";
        BCryptCloseAlgorithmProvider(hAlg, 0);
        CloseHandle(hFile);
        return {};
    }

    std::vector<BYTE> hash_obj(hash_obj_size);
    std::vector<BYTE> digest(hash_len);
    std::vector<BYTE> buf(64 * 1024); // 64 KB buffer — very gentle on Pentium 4 cache & RAM

    st = BCryptCreateHash(hAlg, &hHash, hash_obj.data(), hash_obj_size, nullptr, 0, 0);
    if (st < 0) {
        if (err) *err = "BCryptCreateHash failed";
        BCryptCloseAlgorithmProvider(hAlg, 0);
        CloseHandle(hFile);
        return {};
    }

    bool ok = true;
    DWORD read_bytes = 0;
    while (ReadFile(hFile, buf.data(), static_cast<DWORD>(buf.size()), &read_bytes, nullptr)) {
        if (read_bytes == 0) break;
        if (BCryptHashData(hHash, buf.data(), read_bytes, 0) < 0) {
            if (err) *err = "BCryptHashData failed";
            ok = false;
            break;
        }
    }

    if (ok) {
        if (BCryptFinishHash(hHash, digest.data(), hash_len, 0) < 0) {
            if (err) *err = "BCryptFinishHash failed";
            ok = false;
        } else {
            static const char kHex[] = "0123456789abcdef";
            hex.reserve(hash_len * 2);
            for (DWORD i = 0; i < hash_len; ++i) {
                hex.push_back(kHex[(digest[i] >> 4) & 0xF]);
                hex.push_back(kHex[digest[i] & 0xF]);
            }
        }
    }

    BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    CloseHandle(hFile);
    return hex;
}

} // namespace opendm
