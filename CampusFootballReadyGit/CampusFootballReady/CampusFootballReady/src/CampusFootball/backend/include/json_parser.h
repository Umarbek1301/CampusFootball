#pragma once
#include <cctype>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace campus_football::json {
struct Value {
    enum class Type { Null, Boolean, Number, String, Array, Object } type = Type::Null;
    bool boolean = false;
    std::string scalar;
    std::vector<Value> array;
    std::map<std::string, Value> object;
    const Value* get(const std::string& key) const {
        auto it = object.find(key); return it == object.end() ? nullptr : &it->second;
    }
};
class Parser {
public:
    explicit Parser(const std::string& input) : s_(input) {}
    Value parse() {
        skip(); Value v = value(0); skip();
        if (pos_ != s_.size()) fail("Unexpected characters after JSON value");
        return v;
    }
private:
    const std::string& s_; std::size_t pos_ = 0;
    [[noreturn]] void fail(const char* message) const { throw std::runtime_error(message); }
    void skip() { while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_; }
    bool take(char c) { skip(); if (pos_ < s_.size() && s_[pos_] == c) { ++pos_; return true; } return false; }
    static void appendUtf8(std::string& out, std::uint32_t cp) {
        if (cp <= 0x7F) out.push_back(static_cast<char>(cp));
        else if (cp <= 0x7FF) { out.push_back(static_cast<char>(0xC0 | (cp >> 6))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
        else if (cp <= 0xFFFF) { out.push_back(static_cast<char>(0xE0 | (cp >> 12))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
        else { out.push_back(static_cast<char>(0xF0 | (cp >> 18))); out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
    }
    std::uint32_t hex4() {
        if (pos_ + 4 > s_.size()) fail("Incomplete Unicode escape");
        std::uint32_t n = 0;
        for (int i=0;i<4;++i) { char c=s_[pos_++]; n <<= 4; if(c>='0'&&c<='9')n|=c-'0'; else if(c>='a'&&c<='f')n|=c-'a'+10; else if(c>='A'&&c<='F')n|=c-'A'+10; else fail("Invalid Unicode escape"); }
        return n;
    }
    std::string string() {
        if (!take('"')) fail("Expected JSON string");
        std::string out;
        while (pos_ < s_.size()) {
            unsigned char c=static_cast<unsigned char>(s_[pos_++]);
            if(c=='"') return out;
            if(c<0x20) fail("Control character in JSON string");
            if(c!='\\') { out.push_back(static_cast<char>(c)); continue; }
            if(pos_>=s_.size()) fail("Incomplete JSON escape");
            char e=s_[pos_++];
            switch(e) {
                case '"': out.push_back('"'); break; case '\\': out.push_back('\\'); break; case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break; case 'f': out.push_back('\f'); break; case 'n': out.push_back('\n'); break; case 'r': out.push_back('\r'); break; case 't': out.push_back('\t'); break;
                case 'u': { std::uint32_t cp=hex4();
                    if(cp>=0xD800&&cp<=0xDBFF) { if(pos_+2>s_.size()||s_[pos_]!='\\'||s_[pos_+1]!='u') fail("Missing low surrogate"); pos_+=2; std::uint32_t low=hex4(); if(low<0xDC00||low>0xDFFF) fail("Invalid low surrogate"); cp=0x10000+((cp-0xD800)<<10)+(low-0xDC00); }
                    else if(cp>=0xDC00&&cp<=0xDFFF) fail("Unexpected low surrogate");
                    appendUtf8(out,cp); break; }
                default: fail("Invalid JSON escape");
            }
        }
        fail("Unterminated JSON string");
    }
    Value value(unsigned depth) {
        if(depth>64) fail("JSON nesting limit exceeded");
        skip();
        if(pos_>=s_.size()) fail("Unexpected end of JSON");
        Value v; char c=s_[pos_];
        if(c=='"') { v.type=Value::Type::String; v.scalar=string(); return v; }
        if(c=='{') { ++pos_; v.type=Value::Type::Object; skip(); if(take('}'))return v;
            do { skip(); if(pos_>=s_.size()||s_[pos_]!='"')fail("Object key must be a string"); std::string k=string(); if(!take(':'))fail("Expected colon"); if(v.object.count(k))fail("Duplicate JSON object key"); v.object.emplace(std::move(k),value(depth+1)); } while(take(',')); if(!take('}'))fail("Expected closing brace"); return v; }
        if(c=='[') { ++pos_; v.type=Value::Type::Array; skip(); if(take(']'))return v; do { v.array.push_back(value(depth+1)); if(v.array.size()>1000)fail("JSON array too large"); } while(take(',')); if(!take(']'))fail("Expected closing bracket"); return v; }
        if(s_.compare(pos_,4,"true")==0){pos_+=4;v.type=Value::Type::Boolean;v.boolean=true;return v;}
        if(s_.compare(pos_,5,"false")==0){pos_+=5;v.type=Value::Type::Boolean;return v;}
        if(s_.compare(pos_,4,"null")==0){pos_+=4;return v;}
        std::size_t start=pos_; if(c=='-')++pos_; if(pos_>=s_.size())fail("Invalid JSON number");
        if(s_[pos_]=='0')++pos_; else { if(!std::isdigit(static_cast<unsigned char>(s_[pos_])))fail("Invalid JSON value"); while(pos_<s_.size()&&std::isdigit(static_cast<unsigned char>(s_[pos_])))++pos_; }
        if(pos_<s_.size()&&s_[pos_]=='.'){++pos_;if(pos_>=s_.size()||!std::isdigit(static_cast<unsigned char>(s_[pos_])))fail("Invalid JSON fraction");while(pos_<s_.size()&&std::isdigit(static_cast<unsigned char>(s_[pos_])))++pos_;}
        if(pos_<s_.size()&&(s_[pos_]=='e'||s_[pos_]=='E')){++pos_;if(pos_<s_.size()&&(s_[pos_]=='+'||s_[pos_]=='-'))++pos_;if(pos_>=s_.size()||!std::isdigit(static_cast<unsigned char>(s_[pos_])))fail("Invalid JSON exponent");while(pos_<s_.size()&&std::isdigit(static_cast<unsigned char>(s_[pos_])))++pos_;}
        v.type=Value::Type::Number;v.scalar=s_.substr(start,pos_-start);return v;
    }
};
inline Value parse(const std::string& input) { return Parser(input).parse(); }
}
