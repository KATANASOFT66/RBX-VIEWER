#include "roblox_file.h"

#include <windows.h>
#include <lz4.h>
#include <pugixml.hpp>
#include <zstd.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace rblm {
namespace {

class ParseError final : public std::runtime_error {
public:
    explicit ParseError(const std::string& message) : std::runtime_error(message) {}
};

class Reader {
public:
    Reader() = default;
    explicit Reader(const std::vector<std::uint8_t>& bytes)
        : data_(bytes.data()), size_(bytes.size()) {}
    Reader(const std::uint8_t* data, std::size_t size) : data_(data), size_(size) {}

    std::size_t remaining() const { return size_ - position_; }
    std::size_t position() const { return position_; }
    const std::uint8_t* current() const { return data_ + position_; }
    void skip(std::size_t count) { require(count); position_ += count; }

    void require(std::size_t count) {
        if (count > remaining()) {
            throw ParseError("Unexpected end of file while reading a value");
        }
    }

    std::uint8_t u8() {
        require(1);
        return data_[position_++];
    }

    std::uint16_t u16le() {
        require(2);
        const std::uint16_t value = static_cast<std::uint16_t>(data_[position_]) |
            (static_cast<std::uint16_t>(data_[position_ + 1]) << 8);
        position_ += 2;
        return value;
    }

    std::uint32_t u32le() {
        require(4);
        const std::uint32_t value = static_cast<std::uint32_t>(data_[position_]) |
            (static_cast<std::uint32_t>(data_[position_ + 1]) << 8) |
            (static_cast<std::uint32_t>(data_[position_ + 2]) << 16) |
            (static_cast<std::uint32_t>(data_[position_ + 3]) << 24);
        position_ += 4;
        return value;
    }

    std::int32_t i32le() { return static_cast<std::int32_t>(u32le()); }

    std::uint64_t u64le() {
        require(8);
        std::uint64_t value = 0;
        for (unsigned i = 0; i < 8; ++i) {
            value |= static_cast<std::uint64_t>(data_[position_ + i]) << (i * 8);
        }
        position_ += 8;
        return value;
    }

    float f32le() {
        const std::uint32_t bits = u32le();
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    double f64le() {
        const std::uint64_t bits = u64le();
        double value = 0.0;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    std::string string() {
        const std::uint32_t length = u32le();
        if (length > 64u * 1024u * 1024u) {
            throw ParseError("A string in the file is larger than 64 MiB");
        }
        require(length);
        const std::string value(reinterpret_cast<const char*>(data_ + position_), length);
        position_ += length;
        return value;
    }

    std::vector<std::uint32_t> interleavedWords(std::size_t count, unsigned width) {
        if (width == 0 || width > 4) {
            throw ParseError("Invalid interleaved integer width");
        }
        if (count > (std::numeric_limits<std::size_t>::max() / width)) {
            throw ParseError("Invalid interleaved array size");
        }
        require(count * width);
        std::vector<std::uint32_t> values(count, 0);
        for (unsigned byte = 0; byte < width; ++byte) {
            for (std::size_t i = 0; i < count; ++i) {
                values[i] |= static_cast<std::uint32_t>(data_[position_++]) <<
                    (8u * (width - byte - 1u));
            }
        }
        return values;
    }

    std::vector<std::uint64_t> interleaved64(std::size_t count) {
        if (count > remaining() / 8) throw ParseError("Truncated 64-bit array");
        std::vector<std::uint64_t> values(count, 0);
        for (unsigned byte = 0; byte < 8; ++byte) {
            for (std::size_t i = 0; i < count; ++i) {
                values[i] |= static_cast<std::uint64_t>(u8()) << (8u * (7u - byte));
            }
        }
        return values;
    }

private:
    const std::uint8_t* data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t position_ = 0;
};

std::string formatFloat(float value) {
    if (std::isnan(value)) return "NAN";
    if (std::isinf(value)) return value < 0 ? "-INF" : "INF";
    std::ostringstream stream;
    stream << std::setprecision(7) << value;
    return stream.str();
}

std::string formatDouble(double value) {
    if (std::isnan(value)) return "NAN";
    if (std::isinf(value)) return value < 0 ? "-INF" : "INF";
    std::ostringstream stream;
    stream << std::setprecision(12) << value;
    return stream.str();
}

std::string formatVec3(const Vec3& value) {
    return "(" + formatFloat(value.x) + ", " + formatFloat(value.y) + ", " +
        formatFloat(value.z) + ")";
}

std::string formatColor(const Color& value) {
    return "(" + formatFloat(value.r) + ", " + formatFloat(value.g) + ", " +
        formatFloat(value.b) + ")";
}

std::int32_t unzigzag(std::uint32_t value) {
    return static_cast<std::int32_t>((value >> 1u) ^
        static_cast<std::uint32_t>(-static_cast<std::int32_t>(value & 1u)));
}

float robloxFloat(std::uint32_t value) {
    const std::uint32_t ieee = (value >> 1u) | (value << 31u);
    float result = 0.0f;
    std::memcpy(&result, &ieee, sizeof(result));
    return result;
}

std::vector<float> interleavedRobloxFloats(Reader& reader, std::size_t count) {
    const std::vector<std::uint32_t> words = reader.interleavedWords(count, 4);
    std::vector<float> values;
    values.reserve(count);
    for (const std::uint32_t word : words) values.push_back(robloxFloat(word));
    return values;
}

std::vector<std::int32_t> interleavedInts(Reader& reader, std::size_t count) {
    const std::vector<std::uint32_t> words = reader.interleavedWords(count, 4);
    std::vector<std::int32_t> values;
    values.reserve(count);
    for (const std::uint32_t word : words) values.push_back(unzigzag(word));
    return values;
}

struct DecodedValue {
    std::string value;
    bool hasVector = false;
    bool isCFrame = false;
    Vec3 vector;
    Rotation rotation = IdentityRotation;
    bool hasColor = false;
    Color color;
    bool hasNumber = false;
    double number = 0.0;
};

Rotation basicRotation(std::uint8_t id) {
    if (id == 0 || id > 36) throw ParseError("Invalid CFrame rotation ID");
    const unsigned xId = (id - 1u) / 6u;
    const unsigned yId = (id - 1u) % 6u;
    const Vec3 axes[] { {1,0,0}, {0,1,0}, {0,0,1}, {-1,0,0}, {0,-1,0}, {0,0,-1} };
    const Vec3 x = axes[xId], y = axes[yId];
    const Vec3 z { x.y*y.z-x.z*y.y, x.z*y.x-x.x*y.z, x.x*y.y-x.y*y.x };
    if (z.x*z.x+z.y*z.y+z.z*z.z < 0.5f) throw ParseError("Invalid CFrame basis");
    return { x.x, y.x, z.x, x.y, y.y, z.y, x.z, y.z, z.z };
}

std::int32_t accumulateRef(std::int32_t previous, std::uint32_t encoded) {
    const std::int64_t next = static_cast<std::int64_t>(previous) + unzigzag(encoded);
    if (next < INT32_MIN || next > INT32_MAX) throw ParseError("Referent delta overflows int32");
    return static_cast<std::int32_t>(next);
}

std::string typeName(std::uint8_t type) {
    switch (type) {
    case 0x01: return "String";
    case 0x02: return "Bool";
    case 0x03: return "Int32";
    case 0x04: return "Float32";
    case 0x05: return "Float64";
    case 0x06: return "UDim";
    case 0x07: return "UDim2";
    case 0x08: return "Ray";
    case 0x09: return "Faces";
    case 0x0a: return "Axes";
    case 0x0b: return "BrickColor";
    case 0x0c: return "Color3";
    case 0x0d: return "Vector2";
    case 0x0e: return "Vector3";
    case 0x10: return "CFrame";
    case 0x12: return "Enum";
    case 0x13: return "Referent";
    case 0x14: return "Vector3int16";
    case 0x15: return "NumberSequence";
    case 0x16: return "ColorSequence";
    case 0x17: return "NumberRange";
    case 0x18: return "Rect";
    case 0x19: return "PhysicalProperties";
    case 0x1a: return "Color3uint8";
    case 0x1b: return "Int64";
    case 0x1c: return "SharedString";
    case 0x1d: return "Bytecode";
    case 0x1e: return "OptionalCoordinateFrame";
    case 0x1f: return "UniqueId";
    case 0x20: return "Font";
    case 0x21: return "SecurityCapabilities";
    case 0x22: return "Content";
    case 0x23: return "AssetContentMap";
    default: return "Type 0x" + [&]() {
        std::ostringstream stream;
        stream << std::hex << static_cast<unsigned>(type);
        return stream.str();
    }();
    }
}

std::vector<DecodedValue> decodeValues(
    Reader& reader,
    std::uint8_t type,
    std::size_t count,
    const std::vector<std::string>& sharedStrings);

std::vector<DecodedValue> decodeValues(
    Reader& reader,
    std::uint8_t type,
    std::size_t count,
    const std::vector<std::string>& sharedStrings) {
    std::vector<DecodedValue> values(count);
    const std::string kind = typeName(type);

    if (type == 0x01 || type == 0x1d) {
        for (auto& value : values) {
            value.value = reader.string();
        }
        return values;
    }
    if (type == 0x02) {
        for (auto& value : values) value.value = reader.u8() ? "true" : "false";
        return values;
    }
    if (type == 0x03) {
        const auto decoded = interleavedInts(reader, count);
        for (std::size_t i = 0; i < count; ++i) values[i].value = std::to_string(decoded[i]);
        return values;
    }
    if (type == 0x04) {
        const auto decoded = interleavedRobloxFloats(reader, count);
        for (std::size_t i = 0; i < count; ++i) {
            values[i].value = formatFloat(decoded[i]);
            values[i].hasNumber = true;
            values[i].number = decoded[i];
        }
        return values;
    }
    if (type == 0x05) {
        for (auto& value : values) value.value = formatDouble(reader.f64le());
        return values;
    }
    if (type == 0x06) {
        const auto scales = interleavedRobloxFloats(reader, count);
        const auto offsets = interleavedInts(reader, count);
        for (std::size_t i = 0; i < count; ++i) {
            values[i].value = "{" + formatFloat(scales[i]) + ", " +
                std::to_string(offsets[i]) + "}";
        }
        return values;
    }
    if (type == 0x07) {
        const auto xs = interleavedRobloxFloats(reader, count);
        const auto ys = interleavedRobloxFloats(reader, count);
        const auto xOffsets = interleavedInts(reader, count);
        const auto yOffsets = interleavedInts(reader, count);
        for (std::size_t i = 0; i < count; ++i) {
            values[i].value = "{" + formatFloat(xs[i]) + ", " + std::to_string(xOffsets[i]) +
                "}, {" + formatFloat(ys[i]) + ", " + std::to_string(yOffsets[i]) + "}";
        }
        return values;
    }
    if (type == 0x08) {
        for (auto& value : values) {
            const Vec3 origin { reader.f32le(), reader.f32le(), reader.f32le() };
            const Vec3 direction { reader.f32le(), reader.f32le(), reader.f32le() };
            value.value = "origin " + formatVec3(origin) + ", direction " + formatVec3(direction);
        }
        return values;
    }
    if (type == 0x09 || type == 0x0a) {
        for (auto& value : values) value.value = std::to_string(reader.u8());
        return values;
    }
    if (type == 0x0b || type == 0x12) {
        const auto decoded = reader.interleavedWords(count, 4);
        for (std::size_t i = 0; i < count; ++i) {
            values[i].value = std::to_string(decoded[i]);
            values[i].hasNumber = true;
            values[i].number = decoded[i];
        }
        return values;
    }
    if (type == 0x0c) {
        const auto red = interleavedRobloxFloats(reader, count);
        const auto green = interleavedRobloxFloats(reader, count);
        const auto blue = interleavedRobloxFloats(reader, count);
        for (std::size_t i = 0; i < count; ++i) {
            values[i].hasColor = true;
            values[i].color = { red[i], green[i], blue[i] };
            values[i].value = formatColor(values[i].color);
        }
        return values;
    }
    if (type == 0x0d) {
        const auto x = interleavedRobloxFloats(reader, count);
        const auto y = interleavedRobloxFloats(reader, count);
        for (std::size_t i = 0; i < count; ++i) {
            values[i].value = "(" + formatFloat(x[i]) + ", " + formatFloat(y[i]) + ")";
        }
        return values;
    }
    if (type == 0x0e) {
        const auto x = interleavedRobloxFloats(reader, count);
        const auto y = interleavedRobloxFloats(reader, count);
        const auto z = interleavedRobloxFloats(reader, count);
        for (std::size_t i = 0; i < count; ++i) {
            values[i].hasVector = true;
            values[i].vector = { x[i], y[i], z[i] };
            values[i].value = formatVec3(values[i].vector);
        }
        return values;
    }
    if (type == 0x10) {
        std::vector<std::uint8_t> ids(count);
        for (std::size_t i = 0; i < count; ++i) {
            ids[i] = reader.u8();
            if (ids[i] == 0) {
                for (float& component : values[i].rotation) component = reader.f32le();
            } else {
                values[i].rotation = basicRotation(ids[i]);
            }
        }
        const auto x = interleavedRobloxFloats(reader, count);
        const auto y = interleavedRobloxFloats(reader, count);
        const auto z = interleavedRobloxFloats(reader, count);
        for (std::size_t i = 0; i < count; ++i) {
            values[i].hasVector = true;
            values[i].isCFrame = true;
            values[i].vector = { x[i], y[i], z[i] };
            values[i].value = formatVec3(values[i].vector) + " (rotation id " +
                std::to_string(ids[i]) + ")";
        }
        return values;
    }
    if (type == 0x13) {
        const auto words = reader.interleavedWords(count, 4);
        std::int32_t previous = 0;
        for (std::size_t i = 0; i < count; ++i) {
            previous = accumulateRef(previous, words[i]);
            values[i].value = std::to_string(previous);
        }
        return values;
    }
    if (type == 0x14) {
        for (auto& value : values) {
            const auto x = static_cast<std::int16_t>(reader.u16le());
            const auto y = static_cast<std::int16_t>(reader.u16le());
            const auto z = static_cast<std::int16_t>(reader.u16le());
            value.value = "(" + std::to_string(x) + ", " + std::to_string(y) + ", " +
                std::to_string(z) + ")";
        }
        return values;
    }
    if (type == 0x15 || type == 0x16) {
        const unsigned components = type == 0x15 ? 3u : 5u;
        for (auto& value : values) {
            const std::uint32_t keypoints = reader.u32le();
            if (keypoints > 100000) throw ParseError("Sequence has too many keypoints");
            std::ostringstream stream;
            stream << keypoints << " keypoint" << (keypoints == 1 ? "" : "s");
            for (std::uint32_t k = 0; k < keypoints * components; ++k) {
                static_cast<void>(reader.f32le());
            }
            value.value = stream.str();
        }
        return values;
    }
    if (type == 0x17) {
        for (auto& value : values) {
            const float minimum = reader.f32le();
            const float maximum = reader.f32le();
            value.value = formatFloat(minimum) + " .. " + formatFloat(maximum);
        }
        return values;
    }
    if (type == 0x18) {
        const auto minX = interleavedRobloxFloats(reader, count);
        const auto minY = interleavedRobloxFloats(reader, count);
        const auto maxX = interleavedRobloxFloats(reader, count);
        const auto maxY = interleavedRobloxFloats(reader, count);
        for (std::size_t i = 0; i < count; ++i) {
            values[i].value = "(" + formatFloat(minX[i]) + ", " + formatFloat(minY[i]) +
                ") - (" + formatFloat(maxX[i]) + ", " + formatFloat(maxY[i]) + ")";
        }
        return values;
    }
    if (type == 0x19) {
        for (auto& value : values) {
            const std::uint8_t flags = reader.u8();
            value.value = (flags & 1u) ? "custom" : "default";
            if (flags & 1u) {
                value.value += " physics";
                const unsigned countFloats = (flags & 2u) ? 6u : 5u;
                for (unsigned i = 0; i < countFloats; ++i) static_cast<void>(reader.f32le());
            }
        }
        return values;
    }
    if (type == 0x1a) {
        const auto red = [&]() { std::vector<std::uint8_t> v; v.reserve(count); for (std::size_t i = 0; i < count; ++i) v.push_back(reader.u8()); return v; }();
        const auto green = [&]() { std::vector<std::uint8_t> v; v.reserve(count); for (std::size_t i = 0; i < count; ++i) v.push_back(reader.u8()); return v; }();
        const auto blue = [&]() { std::vector<std::uint8_t> v; v.reserve(count); for (std::size_t i = 0; i < count; ++i) v.push_back(reader.u8()); return v; }();
        for (std::size_t i = 0; i < count; ++i) {
            values[i].hasColor = true;
            values[i].color = { red[i] / 255.0f, green[i] / 255.0f, blue[i] / 255.0f };
            values[i].value = formatColor(values[i].color);
        }
        return values;
    }
    if (type == 0x1b || type == 0x21) {
        const auto raw = reader.interleaved64(count);
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint64_t decoded = (raw[i] >> 1) ^ (0ull - (raw[i] & 1ull));
            values[i].value = type == 0x21 ? std::to_string(decoded) :
                std::to_string(static_cast<std::int64_t>(decoded));
        }
        return values;
    }
    if (type == 0x1c) {
        const auto indexes = reader.interleavedWords(count, 4);
        for (std::size_t i = 0; i < count; ++i) {
            if (indexes[i] >= sharedStrings.size()) throw ParseError("Invalid SharedString index");
            values[i].value = sharedStrings[indexes[i]];
        }
        return values;
    }
    if (type == 0x1e) {
        const std::uint8_t nestedType = reader.u8();
        if (nestedType != 0x10) throw ParseError("Invalid OptionalCoordinateFrame payload");
        values = decodeValues(reader, 0x10, count, sharedStrings);
        const std::uint8_t boolType = reader.u8();
        if (boolType != 0x02) throw ParseError("Invalid OptionalCoordinateFrame presence payload");
        for (auto& value : values) {
            if (!reader.u8()) {
                value.value = "(none)";
                value.hasVector = false;
                value.isCFrame = false;
            }
        }
        return values;
    }
    if (type == 0x1f) {
        if (count > reader.remaining() / 16) throw ParseError("Truncated UniqueId array");
        const std::uint8_t* start = reader.current();
        std::size_t index = 0;
        for (auto& value : values) {
            std::ostringstream stream;
            stream << std::hex << std::setfill('0');
            for (unsigned byte = 0; byte < 16; ++byte) {
                stream << std::setw(2) << static_cast<unsigned>(start[byte * count + index]);
            }
            value.value = stream.str();
            ++index;
        }
        reader.skip(count * 16);
        return values;
    }
    if (type == 0x20) {
        for (auto& value : values) {
            const std::string family = reader.string();
            const auto weight = reader.u16le();
            const auto style = reader.u8();
            const std::string cached = reader.string();
            value.value = family + ", weight " + std::to_string(weight) + ", style " +
                std::to_string(style) + (cached.empty() ? "" : ", cached");
        }
        return values;
    }
    if (type == 0x22) {
        const auto sourceTypes = interleavedInts(reader, count);
        const std::uint32_t uriCount = reader.u32le();
        if (uriCount > 1000000) throw ParseError("Content property has too many URIs");
        std::vector<std::string> uris;
        for (std::uint32_t i = 0; i < uriCount; ++i) uris.push_back(reader.string());
        const std::uint32_t objectCount = reader.u32le();
        const auto refs = reader.interleavedWords(objectCount, 4);
        const std::uint32_t externalCount = reader.remaining() >= 4 ? reader.u32le() : 0;
        if (externalCount) static_cast<void>(reader.interleavedWords(externalCount, 4));
        std::size_t uri = 0, ref = 0;
        std::int32_t previous = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (sourceTypes[i] == 0) values[i].value = "";
            else if (sourceTypes[i] == 1 && uri < uris.size()) values[i].value = uris[uri++];
            else if (sourceTypes[i] == 2 && ref < refs.size()) {
                previous = accumulateRef(previous, refs[ref++]);
                values[i].value = "referent:" + std::to_string(previous);
            } else throw ParseError("Invalid Content source or count");
        }
        if (uri != uris.size() || ref != refs.size()) throw ParseError("Content counts do not match sources");
        return values;
    }
    if (type == 0x23) {
        for (auto& value : values) {
            const std::uint8_t flags = reader.u8();
            if (flags & 1u) value.value = "bundle " + reader.string();
            if (flags & 2u) {
                const std::uint64_t entryCount = reader.u64le();
                if (entryCount > 100000) throw ParseError("AssetContentMap has too many entries");
                for (std::uint64_t i = 0; i < entryCount; ++i) {
                    static_cast<void>(reader.string());
                    static_cast<void>(reader.string());
                }
                value.value = std::to_string(entryCount) + " asset entries";
            }
        }
        return values;
    }

    throw ParseError("Unsupported Roblox binary property type " + kind);
}

std::vector<std::uint8_t> readFile(const std::wstring& path) {
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"rb") != 0 || file == nullptr) {
        throw ParseError("Could not open the selected file");
    }
    if (std::fseek(file, 0, SEEK_END) != 0) {
        std::fclose(file);
        throw ParseError("Could not seek in the selected file");
    }
    const long length = std::ftell(file);
    if (length < 0) {
        std::fclose(file);
        throw ParseError("Could not determine file size");
    }
    if (static_cast<unsigned long long>(length) > 1024ull * 1024ull * 1024ull) {
        std::fclose(file);
        throw ParseError("Files larger than 1 GiB are not supported");
    }
    std::rewind(file);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
    if (!bytes.empty() && std::fread(bytes.data(), 1, bytes.size(), file) != bytes.size()) {
        std::fclose(file);
        throw ParseError("Could not read the selected file");
    }
    std::fclose(file);
    return bytes;
}

std::vector<std::uint8_t> lz4Decompress(
    const std::uint8_t* source,
    std::size_t sourceSize,
    std::size_t destinationSize) {
    if (sourceSize > INT_MAX || destinationSize > INT_MAX) throw ParseError("LZ4 chunk is too large");
    std::vector<std::uint8_t> output(destinationSize);
    const int actual = LZ4_decompress_safe(reinterpret_cast<const char*>(source),
        reinterpret_cast<char*>(output.data()), static_cast<int>(sourceSize), static_cast<int>(destinationSize));
    if (actual < 0 || static_cast<std::size_t>(actual) != destinationSize) {
        throw ParseError("Invalid LZ4 chunk or mismatched decompressed size");
    }
    return output;
}

struct BinaryClass {
    std::uint32_t id = 0;
    std::string name;
    std::vector<std::int32_t> referents;
};

struct PendingProperty {
    std::uint32_t classId = 0;
    std::string name;
    std::string type;
    std::vector<DecodedValue> values;
};

struct ParentPair {
    std::int32_t child = -1;
    std::int32_t parent = -1;
};

void applyProperty(Object& object, const Property& property) {
    if (property.name == "Name") {
        object.name = property.value;
    } else if (property.name == "CFrame" && property.hasVector) {
        object.hasPosition = true;
        object.position = property.vector;
        object.rotation = property.rotation;
    } else if (property.name == "Position" && property.hasVector && !object.hasPosition) {
        object.hasPosition = true;
        object.position = property.vector;
    } else if ((property.name == "Size" || property.name == "size") && property.hasVector) {
        object.hasSize = true;
        object.size = property.vector;
    } else if ((property.name == "Color" || property.name == "Color3uint8") && property.hasColor) {
        object.hasColor = true;
        object.color = property.color;
    } else if (property.name == "Transparency" && property.hasNumber) {
        object.transparency = static_cast<float>(property.number);
    } else if ((property.name == "shape" || property.name == "Shape") && property.hasNumber) {
        object.shape = static_cast<int>(property.number);
    } else if (property.name == "MeshId" || property.name == "MeshID" || property.name == "MeshContent") {
        object.meshContent = property.value;
    } else if (property.name == "TextureID" || property.name == "TextureId" || property.name == "TextureContent") {
        object.textureContent = property.value;
    }
}

Document parseBinary(const std::vector<std::uint8_t>& bytes, const std::string& path) {
    Reader reader(bytes);
    reader.require(32);
    const char expectedMagic[] = "<roblox!";
    if (std::memcmp(reader.current(), expectedMagic, 8) != 0) {
        throw ParseError("The file is not a Roblox binary model (missing <roblox! header)");
    }
    for (int i = 0; i < 8; ++i) static_cast<void>(reader.u8());
    const std::array<std::uint8_t, 6> signature { 0x89, 0xff, 0x0d, 0x0a, 0x1a, 0x0a };
    for (const auto byte : signature) {
        if (reader.u8() != byte) throw ParseError("Invalid Roblox binary signature");
    }
    if (reader.u16le() != 0) throw ParseError("Unsupported Roblox binary format version");
    const std::uint32_t classCount = reader.u32le();
    const std::uint32_t instanceCount = reader.u32le();
    static_cast<void>(reader.u64le());
    if (classCount > 100000 || instanceCount > 5000000) throw ParseError("The file contains too many objects");

    std::vector<BinaryClass> classes;
    std::unordered_map<std::uint32_t, std::size_t> classIndexes;
    std::vector<std::string> sharedStrings;
    std::vector<PendingProperty> pendingProperties;
    std::vector<ParentPair> parentPairs;
    Document document;
    document.filePath = path;
    document.format = "Roblox binary";
    document.stats.declaredClasses = classCount;
    document.stats.declaredInstances = instanceCount;
    bool foundEnd = false, foundParents = false;
    std::size_t totalDecoded = 0, instTotal = 0;

    while (reader.remaining() >= 16) {
        ++document.stats.chunks;
        const std::string chunkName(reinterpret_cast<const char*>(reader.current()), 4);
        for (int i = 0; i < 4; ++i) static_cast<void>(reader.u8());
        const std::uint32_t compressedLength = reader.u32le();
        const std::uint32_t uncompressedLength = reader.u32le();
        static_cast<void>(reader.u32le());
        if (compressedLength > reader.remaining()) throw ParseError("Roblox chunk exceeds file size");
        if (uncompressedLength > 512u * 1024u * 1024u) throw ParseError("Roblox chunk is too large");
        totalDecoded += uncompressedLength;
        if (totalDecoded > 1024ull * 1024ull * 1024ull) throw ParseError("Expanded file is larger than 1 GiB");
        const std::uint8_t* chunkBytes = reader.current();
        std::vector<std::uint8_t> decompressed;
        if (compressedLength == 0) {
            reader.require(uncompressedLength);
            decompressed.assign(chunkBytes, chunkBytes + uncompressedLength);
            reader.skip(uncompressedLength);
        } else {
            reader.require(compressedLength);
            if (compressedLength >= 4 && chunkBytes[0] == 0x28 && chunkBytes[1] == 0xb5 &&
                chunkBytes[2] == 0x2f && chunkBytes[3] == 0xfd) {
                decompressed.resize(uncompressedLength);
                const std::size_t actual = ZSTD_decompress(decompressed.data(), decompressed.size(), chunkBytes, compressedLength);
                if (ZSTD_isError(actual)) throw ParseError(std::string("Zstandard: ") + ZSTD_getErrorName(actual));
                if (actual != uncompressedLength) throw ParseError("Zstandard chunk size mismatch");
                ++document.stats.zstdChunks;
            } else {
                decompressed = lz4Decompress(chunkBytes, compressedLength, uncompressedLength);
                ++document.stats.lz4Chunks;
            }
            reader.skip(compressedLength);
        }

        if (chunkName == "META") {
            Reader chunk(decompressed);
            const std::uint32_t entries = chunk.u32le();
            for (std::uint32_t i = 0; i < entries; ++i) {
                static_cast<void>(chunk.string());
                static_cast<void>(chunk.string());
            }
        } else if (chunkName == "SSTR") {
            Reader chunk(decompressed);
            if (chunk.u32le() != 0) throw ParseError("Unsupported SharedString chunk version");
            const std::uint32_t count = chunk.u32le();
            if (count > 1000000) throw ParseError("Too many shared strings");
            sharedStrings.reserve(count);
            for (std::uint32_t i = 0; i < count; ++i) {
                chunk.require(16);
                for (int byte = 0; byte < 16; ++byte) static_cast<void>(chunk.u8());
                sharedStrings.push_back(chunk.string());
            }
        } else if (chunkName == "INST") {
            Reader chunk(decompressed);
            BinaryClass info;
            info.id = chunk.u32le();
            info.name = chunk.string();
            const std::uint8_t objectFormat = chunk.u8();
            const std::uint32_t count = chunk.u32le();
            instTotal += count;
            if (instTotal > instanceCount) throw ParseError("INST chunks exceed header object count");
            const auto encodedRefs = chunk.interleavedWords(count, 4);
            std::int32_t previous = 0;
            info.referents.reserve(count);
            for (const auto word : encodedRefs) {
                previous = accumulateRef(previous, word);
                if (previous < 0) throw ParseError("Negative instance referent");
                info.referents.push_back(previous);
            }
            if (objectFormat != 0) {
                chunk.require(count);
                for (std::uint32_t i = 0; i < count; ++i) static_cast<void>(chunk.u8());
            }
            if (!classIndexes.emplace(info.id, classes.size()).second) throw ParseError("Duplicate class ID");
            classes.push_back(std::move(info));
        } else if (chunkName == "PROP") {
            Reader chunk(decompressed);
            PendingProperty property;
            property.classId = chunk.u32le();
            property.name = chunk.string();
            if (!chunk.remaining()) {
                document.warnings.push_back("Property without a type: " + property.name);
                continue;
            }
            const std::uint8_t type = chunk.u8();
            const auto classIt = classIndexes.find(property.classId);
            if (classIt == classIndexes.end()) throw ParseError("PROP chunk references an unknown class");
            property.type = typeName(type);
            ++document.stats.propertyChunks;
            const std::size_t count = classes[classIt->second].referents.size();
            if (typeName(type).compare(0, 6, "Type 0") == 0) {
                OpaqueProperty opaque;
                opaque.classId = property.classId;
                opaque.name = property.name;
                opaque.type = type;
                opaque.bytes.assign(chunk.current(), chunk.current() + chunk.remaining());
                document.opaqueProperties.push_back(std::move(opaque));
                ++document.stats.unknownPropertyChunks;
                document.warnings.push_back("Preserved unknown property " + classes[classIt->second].name + "." + property.name);
                continue;
            }
            try {
                property.values = decodeValues(chunk, type, count, sharedStrings);
                if (chunk.remaining()) throw ParseError(std::to_string(chunk.remaining()) + " trailing property bytes");
            } catch (const ParseError& error) {
                throw ParseError(classes[classIt->second].name + "." + property.name + " (" + property.type + "): " + error.what());
            }
            document.stats.propertyValues += count;
            pendingProperties.push_back(std::move(property));
        } else if (chunkName == "PRNT") {
            Reader chunk(decompressed);
            if (chunk.u8() != 0) throw ParseError("Unsupported PRNT chunk version");
            const std::uint32_t count = chunk.u32le();
            if (foundParents || count != instanceCount) throw ParseError("PRNT count does not match file header");
            foundParents = true;
            const auto children = chunk.interleavedWords(count, 4);
            const auto parents = chunk.interleavedWords(count, 4);
            std::int32_t childPrevious = 0;
            std::int32_t parentPrevious = 0;
            parentPairs.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                childPrevious = accumulateRef(childPrevious, children[i]);
                parentPrevious = accumulateRef(parentPrevious, parents[i]);
                parentPairs.push_back({ childPrevious, parentPrevious });
            }
        } else if (chunkName == std::string("END\0", 4) || chunkName == "END ") {
            if (decompressed.size() != 9 || std::memcmp(decompressed.data(), "</roblox>", 9) != 0) {
                throw ParseError("Invalid END chunk");
            }
            foundEnd = true;
            break;
        } else {
            document.warnings.push_back("Ignored binary chunk " + chunkName);
        }
    }
    if (!foundEnd || !foundParents) throw ParseError("Truncated Roblox file: missing PRNT or END chunk");
    if (classes.size() != classCount || instTotal != instanceCount) throw ParseError("Header counts do not match INST chunks");

    document.objects.reserve(instanceCount);
    std::unordered_map<std::int32_t, int> objectByReferent;
    for (const auto& info : classes) {
        for (const std::int32_t referent : info.referents) {
            Object object;
            object.referent = referent;
            object.className = info.name;
            object.name = info.name;
            if (!objectByReferent.emplace(referent, static_cast<int>(document.objects.size())).second) {
                throw ParseError("Duplicate object referent");
            }
            document.objects.push_back(std::move(object));
        }
    }
    if (document.objects.size() != instanceCount) {
        document.warnings.push_back("The header object count does not match INST chunks");
    }

    for (const auto& pending : pendingProperties) {
        const auto classIt = classIndexes.find(pending.classId);
        if (classIt == classIndexes.end()) continue;
        const auto& info = classes[classIt->second];
        for (std::size_t i = 0; i < info.referents.size() && i < pending.values.size(); ++i) {
            const auto objectIt = objectByReferent.find(info.referents[i]);
            if (objectIt == objectByReferent.end()) continue;
            const DecodedValue& decoded = pending.values[i];
            Property property;
            property.name = pending.name;
            property.type = pending.type;
            property.value = decoded.value;
            property.hasVector = decoded.hasVector;
            property.isCFrame = decoded.isCFrame;
            property.vector = decoded.vector;
            property.rotation = decoded.rotation;
            property.hasColor = decoded.hasColor;
            property.color = decoded.color;
            property.hasNumber = decoded.hasNumber;
            property.number = decoded.number;
            document.objects[objectIt->second].properties.push_back(property);
            applyProperty(document.objects[objectIt->second], property);
        }
    }

    std::vector<bool> parentAssigned(document.objects.size(), false);
    for (const auto& pair : parentPairs) {
        const auto childIt = objectByReferent.find(pair.child);
        if (childIt == objectByReferent.end()) throw ParseError("PRNT references a missing child");
        if (parentAssigned[childIt->second]) throw ParseError("Duplicate PRNT child");
        parentAssigned[childIt->second] = true;
        if (pair.parent == -1) {
            document.roots.push_back(childIt->second);
            continue;
        }
        const auto parentIt = objectByReferent.find(pair.parent);
        if (parentIt == objectByReferent.end()) {
            throw ParseError("PRNT references a missing parent");
        }
        document.objects[childIt->second].parent = parentIt->second;
        document.objects[parentIt->second].children.push_back(childIt->second);
    }
    std::vector<bool> visited(document.objects.size(), false);
    std::vector<int> todo = document.roots;
    std::size_t reached = 0;
    while (!todo.empty()) {
        const int index = todo.back(); todo.pop_back();
        if (visited[index]) throw ParseError("Cycle in object hierarchy");
        visited[index] = true; ++reached;
        todo.insert(todo.end(), document.objects[index].children.begin(), document.objects[index].children.end());
    }
    if (reached != document.objects.size()) throw ParseError("Unreachable objects or cycle in hierarchy");
    return document;
}

std::string xmlText(pugi::xml_node node) {
    std::string value;
    for (auto child : node.children()) {
        if (child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata) value += child.value();
        else value += xmlText(child);
    }
    return value;
}

void parseXmlItem(pugi::xml_node node, int parent, Document& document, unsigned depth = 0) {
    if (depth > 512 || document.objects.size() >= 1000000) throw ParseError("XML hierarchy exceeds viewer limits");
    if (!node.attribute("class")) throw ParseError("XML Item has no class");
    Object object;
    object.className = node.attribute("class").value();
    object.name = object.className;
    object.referent = static_cast<std::int32_t>(document.objects.size());
    object.parent = parent;
    const int index = static_cast<int>(document.objects.size());
    document.objects.push_back(std::move(object));
    if (parent >= 0) document.objects[parent].children.push_back(index);
    else document.roots.push_back(index);

    for (auto propertyNode : node.child("Properties").children()) {
            if (!propertyNode.attribute("name")) continue;
            Property property;
            property.name = propertyNode.attribute("name").value();
            property.type = propertyNode.name();
            property.value = xmlText(propertyNode);
            if (property.type == "CoordinateFrame") {
                property.hasVector = true;
                property.isCFrame = true;
                property.vector = { propertyNode.child("X").text().as_float(), propertyNode.child("Y").text().as_float(), propertyNode.child("Z").text().as_float() };
                const char* components[] { "R00", "R01", "R02", "R10", "R11", "R12", "R20", "R21", "R22" };
                for (int i = 0; i < 9; ++i) property.rotation[i] = propertyNode.child(components[i]).text().as_float(IdentityRotation[i]);
                property.value = formatVec3(property.vector);
            } else if (property.type == "Vector3") {
                property.hasVector = true;
                property.vector = { propertyNode.child("X").text().as_float(), propertyNode.child("Y").text().as_float(), propertyNode.child("Z").text().as_float() };
                property.value = formatVec3(property.vector);
            } else if (property.type == "Color3") {
                property.hasColor = true;
                property.color = { propertyNode.child("R").text().as_float(.72f), propertyNode.child("G").text().as_float(.72f), propertyNode.child("B").text().as_float(.72f) };
                property.value = formatColor(property.color);
            } else if (property.type == "Color3uint8") {
                const unsigned color = propertyNode.text().as_uint();
                property.hasColor = true;
                property.color = { ((color >> 16) & 255) / 255.f, ((color >> 8) & 255) / 255.f, (color & 255) / 255.f };
                property.value = formatColor(property.color);
            } else if (property.type == "float" || property.type == "double" || property.type == "int" || property.type == "token") {
                property.hasNumber = true;
                property.number = propertyNode.text().as_double();
            }
            document.objects[index].properties.push_back(property);
            applyProperty(document.objects[index], property);
            ++document.stats.propertyValues;
    }
    for (auto child : node.children("Item")) {
        parseXmlItem(child, index, document, depth + 1);
    }
}

Document parseXml(const std::vector<std::uint8_t>& bytes, const std::string& path) {
    pugi::xml_document xml;
    const auto parsed = xml.load_buffer(bytes.data(), bytes.size(), pugi::parse_default);
    if (!parsed) throw ParseError(std::string("XML at byte ") + std::to_string(parsed.offset) + ": " + parsed.description());
    const auto root = xml.child("roblox");
    if (!root) throw ParseError("XML file does not have a <roblox> root");
    if (root.attribute("version").as_int() != 4) throw ParseError("Unsupported Roblox XML version (expected 4)");
    Document document;
    document.filePath = path;
    document.format = "Roblox XML";
    for (auto child : root.children("Item")) parseXmlItem(child, -1, document);
    document.stats.declaredInstances = document.objects.size();
    return document;
}

std::string narrowPath(const std::wstring& path) {
    if (path.empty()) return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0) return {};
    std::string result(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), result.data(), length, nullptr, nullptr);
    return result;
}

} // namespace

LoadResult LoadFile(const std::wstring& path) {
    try {
        return LoadBytes(readFile(path), narrowPath(path));
    } catch (const std::exception& error) {
        LoadResult result;
        result.error = error.what();
        return result;
    }
}

LoadResult LoadBytes(const std::vector<std::uint8_t>& bytes, const std::string& label) {
    LoadResult result;
    try {
        if (bytes.empty()) throw ParseError("The selected file is empty");
        // Both formats begin with '<'. Always test the complete binary magic first.
        if (bytes.size() >= 8 && std::memcmp(bytes.data(), "<roblox!", 8) == 0) {
            result.document = parseBinary(bytes, label);
        } else {
            result.document = parseXml(bytes, label);
        }
        result.ok = true;
    } catch (const std::exception& error) {
        result.error = error.what();
    }
    return result;
}

} // namespace rblm
