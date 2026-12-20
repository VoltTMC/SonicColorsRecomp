#pragma once
// SHA-256 (FIPS 180-4), plain C++: checks downloaded update packages against the digest
// GitHub publishes for each release asset.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

class Sha256
{
public:
    Sha256();
    void Update(const void* data, size_t len);
    void Final(uint8_t out[32]);

private:
    void Compress(const uint8_t* p);
    uint32_t m_h[8];
    uint8_t m_block[64];
    size_t m_used = 0;
    uint64_t m_bytes = 0;
};

// Lowercase hex SHA-256 of a file, or empty if it cannot be read.
std::string Sha256_FileHex(const std::filesystem::path& path);
