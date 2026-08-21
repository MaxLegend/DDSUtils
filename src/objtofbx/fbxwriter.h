// Minimal binary-FBX (version 7400) document builder and serialiser.
//
// The binary format is a tree of records: each record stores its own end offset, a list of
// typed properties and an optional list of nested records. Array properties may be stored
// raw or deflate-compressed; this writer always stores them raw, which every reader accepts
// and keeps the tool free of a compression dependency.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fbx {

class Node
{
public:
    explicit Node(std::string name) : name_(std::move(name)) {}

    const std::string& name() const { return name_; }

    // Scalar properties.
    Node& Bool(bool value);
    Node& Int16(int16_t value);
    Node& Int32(int32_t value);
    Node& Int64(int64_t value);
    Node& Float(float value);
    Node& Double(double value);
    Node& String(const std::string& value);   // may contain the \0\1 name separator
    Node& Raw(const std::vector<uint8_t>& value);

    // Array properties.
    Node& ArrayInt32(std::vector<int32_t> values);
    Node& ArrayInt64(std::vector<int64_t> values);
    Node& ArrayFloat(std::vector<float> values);
    Node& ArrayDouble(std::vector<double> values);

    // Appends a child and returns it. Children are held by pointer so that a reference
    // taken here stays valid when further siblings are appended.
    Node& Child(std::string name);

    // Writes a `P: name, type, subtype, flags, values...` entry, the FBX property idiom.
    Node& PropInt(const char* name, const char* type, const char* subtype, const char* flags, int32_t value);
    Node& PropDouble(const char* name, const char* type, const char* subtype, const char* flags, double value);
    Node& PropBool(const char* name, const char* type, const char* subtype, const char* flags, bool value);
    Node& PropString(const char* name, const char* type, const char* subtype, const char* flags,
                     const std::string& value);
    Node& PropVector(const char* name, const char* type, const char* subtype, const char* flags,
                     double x, double y, double z);
    Node& PropTime(const char* name, int64_t value);

    void Serialise(std::vector<uint8_t>& out) const;

private:
    // Defined here rather than forward-declared: std::vector needs the complete type
    // where Node's implicit destructor is instantiated, which happens in this header.
    struct Property
    {
        char type = 'I';
        int64_t integer = 0;
        double real = 0.0;
        std::string bytes;
        std::vector<int32_t> arrayInt32;
        std::vector<int64_t> arrayInt64;
        std::vector<float> arrayFloat;
        std::vector<double> arrayDouble;
    };

    std::string name_;
    std::vector<Property> properties_;
    std::vector<std::unique_ptr<Node>> children_;
};

// FBX object names are stored as "name\0\1Class".
std::string ObjectName(const std::string& name, const char* fbxClass);

// Serialises the root-level records with the standard header and footer.
bool WriteDocument(const std::wstring& path, const std::vector<Node>& roots, std::wstring& error);

}  // namespace fbx
