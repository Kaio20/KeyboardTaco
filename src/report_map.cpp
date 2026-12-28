#include "keyboard_taco/report_map.hpp"
#include <algorithm>
#include <limits>

namespace keyboard_taco {
namespace {
constexpr unsigned max_report_bits=4096, max_usages=1024, max_map=4096;
constexpr std::uint32_t keyboard_page=0x07;
struct Global {
    std::uint32_t page=0, size=0, count=0;
    std::int64_t logical_min=0;
    std::uint8_t id=0;
};
std::int64_t signed_value(std::uint32_t v,unsigned n) {
    if (!n) return 0;
    const unsigned bits=n*8;
    const std::uint64_t limit=std::uint64_t(1)<<bits;
    return (v&(limit>>1)) ? static_cast<std::int64_t>(v)-static_cast<std::int64_t>(limit) : v;
}
std::uint32_t expanded_usage(std::uint32_t value,unsigned n,std::uint32_t page) {
    return n==4 ? value : ((page&0xffffu)<<16)|(value&0xffffu);
}
bool keyboard_usage(std::uint32_t u) { return (u>>16)==keyboard_page; }
std::uint32_t read_bits(const std::uint8_t* b,std::size_t offset,unsigned bits) {
    std::uint32_t v=0;
    for (unsigned i=0;i<bits;++i)
        if ((b[(offset+i)/8]>>((offset+i)%8))&1u) v|=std::uint32_t(1)<<i;
    return v;
}
bool add_key(std::uint32_t usage,Bitmap& b) {
    if (!keyboard_usage(usage)) return true;
    const unsigned k=usage&0xffffu;
    if (k>=1&&k<=3) return false; // ErrorRollOver / POSTFail / ErrorUndefined
    if (k>=4&&k<=0xe7) b[k/64] |= std::uint64_t(1)<<(k%64);
    return true;
}
}
const ReportMap::Report* ReportMap::find(std::uint8_t id) const {
    for (const auto& r:reports_) if (r.id==id) return &r;
    return nullptr;
}
ReportMap::Report& ReportMap::get(std::uint8_t id) {
    for (auto& r:reports_) if (r.id==id) return r;
    reports_.push_back({id,0,{}});
    return reports_.back();
}
bool ReportMap::fail(const char* message) {
    error_=message; reports_.clear(); report_ids_=false; return false;
}
bool ReportMap::parse(const std::uint8_t* bytes,std::size_t length) {
    reports_.clear(); error_.clear(); report_ids_=false;
    if (!bytes||!length||length>max_map) return fail("invalid or oversized Report Map");
    Global g;
    std::vector<Global> stack;
    std::vector<std::uint32_t> usages;
    bool have_min=false;
    std::uint32_t range_min=0;
    unsigned collections=0;
    bool implicit_input=false;
    for (std::size_t p=0;p<length;) {
        const auto prefix=bytes[p++];
        if (prefix==0xfe) return fail("long HID items are not supported");
        const unsigned n=(prefix&3)==3 ? 4 : prefix&3;
        const unsigned type=(prefix>>2)&3, tag=prefix>>4;
        if (n>length-p) return fail("truncated HID item");
        std::uint32_t v=0;
        for (unsigned i=0;i<n;++i) v|=std::uint32_t(bytes[p++])<<(8*i);
        if (type==1) {
            switch(tag) {
                case 0: g.page=v; break;
                case 1: g.logical_min=signed_value(v,n); break;
                case 7: g.size=v; break;
                case 8:
                    if (!v||v>255) return fail("invalid Report ID");
                    g.id=static_cast<std::uint8_t>(v); report_ids_=true; break;
                case 9: g.count=v; break;
                case 10:
                    if (stack.size()>=16) return fail("global stack overflow");
                    stack.push_back(g); break;
                case 11:
                    if (stack.empty()) return fail("global stack underflow");
                    g=stack.back(); stack.pop_back(); break;
                default: break;
            }
        } else if (type==2) {
            switch(tag) {
                case 0:
                    if (usages.size()>=max_usages) return fail("too many HID usages");
                    usages.push_back(expanded_usage(v,n,g.page)); break;
                case 1:
                    if (have_min) return fail("unfinished usage range");
                    range_min=expanded_usage(v,n,g.page); have_min=true; break;
                case 2: {
                    const auto end=expanded_usage(v,n,g.page);
                    if (!have_min||end<range_min||(end>>16)!=(range_min>>16)||
                        std::uint64_t(end)-range_min+1>max_usages-usages.size())
                        return fail("invalid or oversized usage range");
                    for (std::uint64_t u=range_min;u<=end;++u)
                        usages.push_back(static_cast<std::uint32_t>(u));
                    have_min=false; break;
                }
                case 10: return fail("HID delimiter sets not supported");
                default: break;
            }
        } else if (type==0) {
            if (have_min) return fail("incomplete HID usage range");
            if (tag==8) { // Input
                if (!g.count||!g.size||g.size>32||g.count>max_report_bits||
                    std::uint64_t(g.count)*g.size>max_report_bits)
                    return fail("invalid input report size/count");
                if (!g.id) implicit_input=true;
                auto& r=get(g.id);
                const std::size_t span=std::size_t(g.count)*g.size;
                if (r.bits+span>max_report_bits) return fail("oversized input report");
                const bool constant=(v&1)!=0, variable=(v&2)!=0;
                if (!constant&&std::any_of(usages.begin(),usages.end(),keyboard_usage)) {
                    // Relative keyboard fields are not supported; avoid stuck state.
                    if (v&4) return fail("relative keyboard input not supported");
                    if (r.keyboard_fields.size()>=128) return fail("too many keyboard fields");
                    r.keyboard_fields.push_back({r.bits,g.size,g.count,variable,g.logical_min,usages});
                }
                r.bits+=span;
            } else if (tag==10) {
                if (++collections>64) return fail("nested collections too deep");
            } else if (tag==12) {
                if (!collections) return fail("collection underflow");
                --collections;
            }
            usages.clear(); have_min=false;
        } // reserved short items consume their declared bytes, but no state.
    }
    if (collections||!stack.empty()||have_min) return fail("incomplete HID map");
    if (report_ids_&&implicit_input) return fail("mixed numbered and unnumbered input reports");
    if (keyboardIds().empty()) return fail("no keyboard input reports");
    return true;
}
bool ReportMap::hasKeyboard(std::uint8_t id) const {
    auto r=find(id); return r&&!r->keyboard_fields.empty();
}
std::size_t ReportMap::inputBytes(std::uint8_t id) const {
    auto r=find(id); return r?(r->bits+7)/8:0;
}
std::vector<std::uint8_t> ReportMap::keyboardIds() const {
    std::vector<std::uint8_t> ids;
    for(const auto& r:reports_) if(!r.keyboard_fields.empty()) ids.push_back(r.id);
    return ids;
}
bool ReportMap::decode(std::uint8_t id,const std::uint8_t* payload,
                       std::size_t length,Bitmap& output) const {
    const auto* report=find(id);
    if (!report||report->keyboard_fields.empty()||!payload||
        length!=(report->bits+7)/8) return false;
    Bitmap decoded{};
    for (const auto& f:report->keyboard_fields) {
        for (unsigned i=0;i<f.count;++i) {
            const auto v=read_bits(payload,f.offset+std::size_t(i)*f.bits,f.bits);
            if (f.variable) {
                if (v!=0) {
                    auto index=std::min<std::size_t>(i,f.usages.size()-1);
                    if (!add_key(f.usages[index],decoded)) return false;
                }
            } else {
                // Array values select an entry in the local usage table, starting
                // at logical minimum. Null/out-of-range selectors are ignored.
                const std::int64_t value=f.logical_min<0
                    ? ((v&(std::uint64_t(1)<<(f.bits-1))) ?
                        std::int64_t(v)-std::int64_t(std::uint64_t(1)<<f.bits):v)
                    : v;
                const auto index=value-f.logical_min;
                if (index>=0&&std::uint64_t(index)<f.usages.size())
                    if (!add_key(f.usages[static_cast<std::size_t>(index)],decoded)) return false;
            }
        }
    }
    output=decoded;
    return true;
}
} // namespace keyboard_taco
