#include "fp64_weight.hpp"
#include <iostream>
#include <charconv>
#include <sstream>

namespace {
using namespace muse_audit;
template<class T> void put(std::string& s,T v) { s.append(reinterpret_cast<const char*>(&v),sizeof v); }
void name(std::string& s,const std::string& v) { put(s,u64(v.size())); s+=v; }
std::string file(u32 type=14,u64 dim=256,u64 rows=1,u64 off=32,std::string key="q",u32 align=32,u32 rank=2) {
    std::string s="GGUF";
    put(s,u32(3)); put(s,u64(2)); put(s,u64(1));
    name(s,"general.alignment"); put(s,u32(4)); put(s,align);
    name(s,"f"); put(s,u32(1)); put(s,u64(2)); put(s,u32(0)); put(s,u64(0));
    name(s,key); put(s,rank); put(s,dim); put(s,rows); put(s,type); put(s,off);
    s.resize(size_t(aligned(s.size(),32)+242),'\0');
    return s;
}
Directory read(const std::string& s) {
    std::istringstream f(s, std::ios::binary);
    return Header(f).parse();
}
template<class F> void reject(F fn, const std::string& why) {
    try { fn(); } catch (const std::runtime_error& e) {
        if (std::string(e.what()).find(why) != std::string::npos) return;
        throw;
    }
    throw std::runtime_error("accepted broken input " + why);
}
void test_header() {
    auto s=file();
    auto d=read(s);
    check(d.tensor("f").kind.id==0 && d.tensor("q").kind.id==14 &&
          d.tensor("q").bytes==210 && d.tensor("q").end==s.size(), "mixed last byte");
    reject([&]{read(file(255));},"unsupported");
    reject([&]{read(file(14,255));},"block");
    reject([&]{read(file(14,0));},"dimension");
    reject([&]{read(file(14,256,1,32,"q",32,5));},"rank");
    reject([&]{read(file(14,256,1,32,"q",33));},"alignment");
    reject([&]{read(file(14,256,1,1));},"unaligned");
    reject([&]{read(file(14,256,1,0));},"overlap");
    reject([&]{read(file(14,256,1,32,"f"));},"duplicate");
    reject([&]{read(file(14,256,1,UINT64_MAX-31));},"overflow");
    reject([&]{read(file(14,256,INT64_MAX));},"overflow");
    reject([&]{read(file(14,256,2));},"truncated");
    reject([&]{read(s.substr(0,s.size()-1));},"truncated");
    reject([&]{read(s.substr(0,52));},"truncated");
    reject([&]{read(s.substr(0,8)+std::string(8,'\xff')+s.substr(16));},"counts");
    reject([&]{read(s.substr(0,24)+std::string(8,'\xff')+s.substr(32));},"truncated");
    reject([&]{read("BAD!"+s.substr(4));},"GGUF v3");
    reject([&]{validate_muse(d);},"30B");
    std::cout << "PASS mixed F32/Q6_K + 17 rejected malformed or unsupported inputs\n";
}
void test_parts() {
    auto s=file();
    auto a=read(s), b=read(s);
    a.arch="test";
    a.meta={{"split.no",0},{"split.count",2},{"split.tensors.count",4}};
    b.meta=a.meta;
    b.meta["split.no"]=1;
    b.tensors.clear();
    for (const auto& [key,t] : a.tensors) {
        auto v=t;
        v.name="b."+key;
        b.tensors.emplace(v.name,v);
    }
    validate_parts({a,b});
    reject([&]{validate_parts({a});},"split.count");
    reject([&]{validate_parts({b,a});},"primary");
    reject([&]{validate_parts({a,a});},"split.no");
    auto c=b;
    c.meta.erase("split.count");
    reject([&]{validate_parts({a,c});},"missing split.count");
    c=b; c.meta["split.tensors.count"]=9;
    reject([&]{validate_parts({a,c});},"wrong split.tensors");
    c=b; c.arch="other";
    reject([&]{validate_parts({a,c});},"conflict");
    c=b; c.tensors.erase("b.q");
    reject([&]{validate_parts({a,c});},"missing or extra");
    c=b; c.tensors=a.tensors;
    reject([&]{validate_parts({a,c});},"duplicate tensor");
    auto remote=[&](size_t bytes,u64 num) {
        std::istringstream f(s.substr(0,bytes),std::ios::binary);
        return Header(f,num).parse();
    };
    check(remote(size_t(a.data_start),s.size()).tensor("q").end==s.size(),"last byte of remote tensor");
    reject([&]{remote(size_t(a.data_start),s.size()-1);},"truncated tensor");
    reject([&]{remote(size_t(a.data_start)+1,s.size());},"inexact header");
    reject([&]{remote(size_t(a.data_start),1);},"declared length");
    std::cout << "PASS split directory and 11 rejected split/remote inputs\n";
}
void test_weights() {
    byte b[420]{};
    b[0]=1; check(half_scale(b)==0x1p-24,"subnormal");
    b[1]=128; check(half_scale(b)==-0x1p-24,"negative subnormal");
    b[0]=255; b[1]=123; check(half_scale(b)==65504,"largest finite scale");
    b[0]=0; b[1]=124; reject([&]{ at(format(12),b,0); },"non-finite");
    b[1]=60; b[3]=56; b[4]=0x83; b[8]=0x45; b[12]=0x42;
    b[16]=7; b[80]=15;
    check(at(format(12),b,0)==18.5 && at(format(12),b,128)==500,"Q4_K high scale and min");
    b[16]=17; b[48]=7; b[112]=15;
    check(at(format(13),b,0)==66.5 && at(format(13),b,128)==1044,"Q5_K high bit");
    std::fill_n(b,420,byte{});
    b[209]=60; b[192]=128; b[207]=255; b[127]=240; b[191]=192;
    b[210+209]=188; b[210+192]=2;
    check(at(format(14),b,0)==4096 && at(format(14),b,255)==-31 &&
          at(format(14),b,256)==64,"Q6_K signed offsets, bank and block transitions");
    std::fill_n(b,420,byte{});
    b[1]=60; b[66]=1; b[74]=1; b[65]=255; b[73]=128; b[105]=128; b[109]=240;
    check(at(format(21),b,0)==-7 && at(format(21),b,2)==9 &&
          at(format(21),b,255)==-465,"IQ3_S high dictionary index, signs, scales");
    std::fill_n(b,420,byte{});
    b[1]=60; b[2]=2; b[3]=192; b[4]=1; b[7]=240; b[8]=240; b[135]=240;
    check(at(format(23),b,0)==-127 && at(format(23),b,16)==113 &&
          at(format(23),b,255)==3503, "IQ4_XS nonlinear dictionary, high scale");
    float v=-.375f;
    std::memcpy(b,&v,4); check(at(format(0),b,0)==-.375,"F32 exact");
    std::fill_n(b,420,byte{});
    b[0]=128; b[1]=63; b[2]=128; b[3]=191;
    check(at(format(30),b,0)==1 && at(format(30),b,1)==-1,"BF16 sign");
    b[0]=1; b[1]=0;
    check(at(format(30),b,0)==0x1p-133,"BF16 minimum subnormal");
    b[0]=128; b[1]=127;
    reject([&]{at(format(30),b,0);},"non-finite");
    std::fill_n(b,420,byte{});
    b[1]=60; b[2]=129; b[4]=1; b[5]=128; b[6]=240; b[21]=128;
    b[23]=188;
    check(at(format(6),b,0)==0 && at(format(6),b,1)==-16 && at(format(6),b,7)==0 &&
          at(format(6),b,16)==15 && at(format(6),b,31)==8 && at(format(6),b,32)==16,
          "Q5_0 high-plane, nibble, sign and block transitions");
    b[2]=128; b[3]=255; b[33]=127; b[35]=188; b[36]=1;
    check(at(format(8),b,0)==-128 && at(format(8),b,1)==-1 &&
          at(format(8),b,31)==127 && at(format(8),b,32)==-1,"Q8_0 signed extrema");
    std::cout << "PASS nine storage formats, subnormal, finite bound, sign and bit-plane checks\n";
}
}
int main(int argc,char** argv) try {
    test_header();
    test_parts();
    test_weights();
    if (argc==1) return 0;
    if (std::string(argv[1])=="--parts") {
        check(argc>=6 && (argc-3)%3==0 && argc<=3+3*256,
              "usage: --parts ARCH (SIZE HEADER INVENTORY.csv)+");
        std::vector<Directory> parts;
        for (int j=3; j<argc; j+=3) {
            const std::string arg=argv[j];
            u64 size=0;
            auto more=std::from_chars(arg.data(),arg.data()+arg.size(),size);
            check(more.ec==std::errc{} && more.ptr==arg.data()+arg.size() && size, "bad range total");
            std::ifstream f(argv[j+1],std::ios::binary);
            check(f.is_open(),"missing header");
            parts.push_back(Header(f,size).parse());
        }
        validate_parts(parts);
        check(parts[0].arch==argv[2],"unexpected primary architecture");
        for (size_t i=0; i<parts.size(); ++i) {
            auto& d=parts[i];
            d.write(argv[5+i*3]);
            std::cout << "PASS " << parts.front().arch << " shard=" << i
                      << " tensors=" << d.tensors.size() << " data_start=" << d.data_start
                      << " file_size=" << d.file_bytes << '\n';
        }
        return 0;
    }
    check(argc==3,"usage: fp64_gguf_test MODEL INVENTORY.csv");
    std::ifstream in(argv[1],std::ios::binary);
    check(in.is_open(),"cannot open GGUF for reading (missing, denied or in exclusive use)");
    auto d=Header(in).parse();
    validate_muse(d);
    d.write(argv[2]);
    for (auto f : types) {
        u64 count=0,blocks=0,bytes=0;
        for (auto& [k,t]:d.tensors) if (f.id==t.kind.id) {
            ++count; blocks+=t.blocks; bytes+=t.bytes;
        }
        std::cout << f.name << " tensors=" << count << " blocks=" << blocks << " bytes=" << bytes << '\n';
    }
    std::cout << "PASS " << d.tensors.size() << " tensors, data_start=" << d.data_start << " file_size=" << d.file_bytes << '\n';
    return 0;
} catch(const std::exception& e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
}
