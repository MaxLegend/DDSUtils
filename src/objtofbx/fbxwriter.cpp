#include "fbxwriter.h"

#include <cstdio>
#include <cstring>

namespace fbx {

namespace {

template <typename T>
void Put(std::vector<uint8_t>& out, T value)
{
    const uint8_t* raw = reinterpret_cast<const uint8_t*>(&value);
    out.insert(out.end(), raw, raw + sizeof(T));
}

void PutBytes(std::vector<uint8_t>& out, const void* data, size_t size)
{
    const uint8_t* raw = static_cast<const uint8_t*>(data);
    out.insert(out.end(), raw, raw + size);
}

void PatchUint32(std::vector<uint8_t>& out, size_t offset, uint32_t value)
{
    std::memcpy(out.data() + offset, &value, sizeof(value));
}

// Arrays are written uncompressed (encoding 0): length, encoding, byte count, payload.
template <typename T>
void PutArray(std::vector<uint8_t>& out, char type, const std::vector<T>& values)
{
    out.push_back(static_cast<uint8_t>(type));
    Put<uint32_t>(out, static_cast<uint32_t>(values.size()));
    Put<uint32_t>(out, 0);
    Put<uint32_t>(out, static_cast<uint32_t>(values.size() * sizeof(T)));
    if (!values.empty())
        PutBytes(out, values.data(), values.size() * sizeof(T));
}

constexpr size_t kNullRecordSize = 13;  // 3 x uint32 + 1 byte name length, all zero

}  // namespace

// ------------------------------------------------------------------- properties

Node& Node::Bool(bool value)
{
    Property p;
    p.type = 'C';
    p.integer = value ? 1 : 0;
    properties_.push_back(std::move(p));
    return *this;
}

Node& Node::Int16(int16_t value)
{
    Property p;
    p.type = 'Y';
    p.integer = value;
    properties_.push_back(std::move(p));
    return *this;
}

Node& Node::Int32(int32_t value)
{
    Property p;
    p.type = 'I';
    p.integer = value;
    properties_.push_back(std::move(p));
    return *this;
}

Node& Node::Int64(int64_t value)
{
    Property p;
    p.type = 'L';
    p.integer = value;
    properties_.push_back(std::move(p));
    return *this;
}

Node& Node::Float(float value)
{
    Property p;
    p.type = 'F';
    p.real = value;
    properties_.push_back(std::move(p));
    return *this;
}

Node& Node::Double(double value)
{
    Property p;
    p.type = 'D';
    p.real = value;
    properties_.push_back(std::move(p));
    return *this;
}

Node& Node::String(const std::string& value)
{
    Property p;
    p.type = 'S';
    p.bytes = value;
    properties_.push_back(std::move(p));
    return *this;
}

Node& Node::Raw(const std::vector<uint8_t>& value)
{
    Property p;
    p.type = 'R';
    p.bytes.assign(reinterpret_cast<const char*>(value.data()), value.size());
    properties_.push_back(std::move(p));
    return *this;
}

Node& Node::ArrayInt32(std::vector<int32_t> values)
{
    Property p;
    p.type = 'i';
    p.arrayInt32 = std::move(values);
    properties_.push_back(std::move(p));
    return *this;
}

Node& Node::ArrayInt64(std::vector<int64_t> values)
{
    Property p;
    p.type = 'l';
    p.arrayInt64 = std::move(values);
    properties_.push_back(std::move(p));
    return *this;
}

Node& Node::ArrayFloat(std::vector<float> values)
{
    Property p;
    p.type = 'f';
    p.arrayFloat = std::move(values);
    properties_.push_back(std::move(p));
    return *this;
}

Node& Node::ArrayDouble(std::vector<double> values)
{
    Property p;
    p.type = 'd';
    p.arrayDouble = std::move(values);
    properties_.push_back(std::move(p));
    return *this;
}

Node& Node::Child(std::string name)
{
    children_.push_back(std::unique_ptr<Node>(new Node(std::move(name))));
    return *children_.back();
}

// ------------------------------------------------------------ P: property idiom

namespace {

Node& BeginProp(Node& parent, const char* name, const char* type, const char* subtype, const char* flags)
{
    Node& p = parent.Child("P");
    p.String(name).String(type).String(subtype).String(flags);
    return p;
}

}  // namespace

Node& Node::PropInt(const char* name, const char* type, const char* subtype, const char* flags, int32_t value)
{
    BeginProp(*this, name, type, subtype, flags).Int32(value);
    return *this;
}

Node& Node::PropDouble(const char* name, const char* type, const char* subtype, const char* flags, double value)
{
    BeginProp(*this, name, type, subtype, flags).Double(value);
    return *this;
}

Node& Node::PropBool(const char* name, const char* type, const char* subtype, const char* flags, bool value)
{
    BeginProp(*this, name, type, subtype, flags).Int32(value ? 1 : 0);
    return *this;
}

Node& Node::PropString(const char* name, const char* type, const char* subtype, const char* flags,
                       const std::string& value)
{
    BeginProp(*this, name, type, subtype, flags).String(value);
    return *this;
}

Node& Node::PropVector(const char* name, const char* type, const char* subtype, const char* flags,
                       double x, double y, double z)
{
    BeginProp(*this, name, type, subtype, flags).Double(x).Double(y).Double(z);
    return *this;
}

Node& Node::PropTime(const char* name, int64_t value)
{
    BeginProp(*this, name, "KTime", "Time", "").Int64(value);
    return *this;
}

// ------------------------------------------------------------------ serialising

void Node::Serialise(std::vector<uint8_t>& out) const
{
    // End offset and property list length are only known once the body is written, so their
    // slots are reserved and patched afterwards.
    const size_t endOffsetSlot = out.size();
    Put<uint32_t>(out, 0);
    Put<uint32_t>(out, static_cast<uint32_t>(properties_.size()));
    const size_t propLenSlot = out.size();
    Put<uint32_t>(out, 0);
    out.push_back(static_cast<uint8_t>(name_.size()));
    PutBytes(out, name_.data(), name_.size());

    const size_t propertyStart = out.size();
    for (const Property& p : properties_)
    {
        switch (p.type)
        {
            case 'C': out.push_back('C'); out.push_back(static_cast<uint8_t>(p.integer)); break;
            case 'Y': out.push_back('Y'); Put<int16_t>(out, static_cast<int16_t>(p.integer)); break;
            case 'I': out.push_back('I'); Put<int32_t>(out, static_cast<int32_t>(p.integer)); break;
            case 'L': out.push_back('L'); Put<int64_t>(out, p.integer); break;
            case 'F': out.push_back('F'); Put<float>(out, static_cast<float>(p.real)); break;
            case 'D': out.push_back('D'); Put<double>(out, p.real); break;
            case 'S':
            case 'R':
                out.push_back(static_cast<uint8_t>(p.type));
                Put<uint32_t>(out, static_cast<uint32_t>(p.bytes.size()));
                PutBytes(out, p.bytes.data(), p.bytes.size());
                break;
            case 'i': PutArray(out, 'i', p.arrayInt32); break;
            case 'l': PutArray(out, 'l', p.arrayInt64); break;
            case 'f': PutArray(out, 'f', p.arrayFloat); break;
            case 'd': PutArray(out, 'd', p.arrayDouble); break;
            default: break;
        }
    }
    PatchUint32(out, propLenSlot, static_cast<uint32_t>(out.size() - propertyStart));

    if (!children_.empty())
    {
        for (const std::unique_ptr<Node>& child : children_)
            child->Serialise(out);
        out.insert(out.end(), kNullRecordSize, 0);  // terminates the nested list
    }

    PatchUint32(out, endOffsetSlot, static_cast<uint32_t>(out.size()));
}

std::string ObjectName(const std::string& name, const char* fbxClass)
{
    std::string result = name;
    result.push_back('\0');
    result.push_back('\1');
    result += fbxClass;
    return result;
}

bool WriteDocument(const std::wstring& path, const std::vector<Node>& roots, std::wstring& error)
{
    std::vector<uint8_t> data;
    data.reserve(1u << 20);

    const char header[] = "Kaydara FBX Binary  ";
    PutBytes(data, header, 20);
    data.push_back(0x00);
    data.push_back(0x1A);
    data.push_back(0x00);
    Put<uint32_t>(data, 7400);

    for (const Node& root : roots)
        root.Serialise(data);
    data.insert(data.end(), kNullRecordSize, 0);  // terminates the top-level list

    // Footer: an all-zero file id, padding to a 16-byte boundary, the version again and the
    // fixed closing magic. Readers tolerate its absence, but the official SDK expects it.
    data.insert(data.end(), 16, 0);
    while (data.size() % 16 != 0) data.push_back(0);
    data.insert(data.end(), 4, 0);
    Put<uint32_t>(data, 7400);
    data.insert(data.end(), 120, 0);
    static const uint8_t kMagic[16] = { 0xF8, 0x5A, 0x8C, 0x6A, 0xDE, 0xF5, 0xD9, 0x7E,
                                        0xEC, 0xE9, 0x0C, 0xE3, 0x75, 0x8F, 0x29, 0x0B };
    PutBytes(data, kMagic, sizeof(kMagic));

    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f)
    {
        error = L"cannot create file";
        return false;
    }
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    const bool closed = std::fclose(f) == 0;

    if (!ok || !closed)
    {
        error = L"disk write failed";
        ::_wremove(path.c_str());
        return false;
    }
    return true;
}

}  // namespace fbx
