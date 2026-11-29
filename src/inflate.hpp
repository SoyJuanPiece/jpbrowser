// inflate.hpp — DEFLATE/zlib/gzip (RFC 1950/1951/1952) desde cero + crc32/adler32
#pragma once
#include <cstdint>
#include <vector>
#include <string>
#include <string_view>

namespace jp {

// Descomprime deflate raw (RFC 1951). Lanza std::runtime_error en error.
std::vector<uint8_t> inflate_raw(const uint8_t* data, size_t len, size_t expected_out = 0);

// Descomprime zlib (con header CMF/FLG) — para PNG IDAT
std::vector<uint8_t> inflate_zlib(const uint8_t* data, size_t len);

// Descomprime gzip (con header 1f 8b) — Content-Encoding: gzip
std::vector<uint8_t> inflate_gzip(const uint8_t* data, size_t len);

// Detecta formato y descomprime (gzip → zlib → raw)
std::vector<uint8_t> inflate_auto(const uint8_t* data, size_t len);

// Comprime con deflate (LZ77 + Huffman fijo) — para PNG de salida y requests
std::vector<uint8_t> deflate_raw(const uint8_t* data, size_t len, int level = 6);

// Envuelve en zlib (para PNG IDAT)
std::vector<uint8_t> deflate_zlib(const uint8_t* data, size_t len);

// Envuelve en gzip (para Content-Encoding si hiciera falta)
std::vector<uint8_t> deflate_gzip(const uint8_t* data, size_t len);

uint32_t crc32(const uint8_t* data, size_t len, uint32_t seed = 0);
uint32_t adler32(const uint8_t* data, size_t len, uint32_t seed = 1);

} // namespace jp
