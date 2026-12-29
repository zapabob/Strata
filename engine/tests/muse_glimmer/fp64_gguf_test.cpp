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
    // The compressed payload fits in uint64_t while the logical size does not.
    reject([&]{read(file(41,128,u64(1)<<57));},"overflow");
    reject([&]{read(file(41,128,u64(1)<<55));},"overflow");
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
void test_metadata_shard() {
    std::string s="GGUF";
    put(s,u32(3)); put(s,u64(0)); put(s,u64(4));
    name(s,"general.architecture"); put(s,u32(8)); name(s,"deepseek41");
    name(s,"split.no"); put(s,u32(2)); const auto no=s.size(); put(s,std::uint16_t(0));
    name(s,"split.count"); put(s,u32(2)); put(s,std::uint16_t(2));
    name(s,"split.tensors.count"); put(s,u32(5)); put(s,std::int32_t(2));
    s.resize(size_t(aligned(s.size(),32)),'\0');
    auto head=read(s), part=read(file());
    part.meta=head.meta;
    part.meta["split.no"]=1;
    validate_parts({head,part});
    reject([&]{validate_parts({head});},"split.count");
    reject([&]{read(s+"x");},"empty shard");
    reject([&]{read(s.substr(0,s.size()-1));},"empty shard");
    s[no]=1;
    reject([&]{read(s);},"empty shard");
    auto empty=part; empty.tensors.clear();
    reject([&]{validate_parts({head,empty});},"empty shard");
    std::cout << "PASS metadata-only primary shard and 5 negative cases\n";
}

void test_extra_formats() {
    byte b[420]{};
    auto unit=[&](int scale=0) { std::fill_n(b,420,byte{}); b[scale+1]=60; };
    auto expect=[&](u32 id, int i, double v) {
        const auto f=format(id);
        check(at(f,b,i)==v,std::string("wrong ")+f.name+" at "+std::to_string(i));
    };
    unit(); b[2]=1; expect(1,0,1); expect(1,1,0x1p-24);
    b[3]=124; reject([&]{at(format(1),b,1);},"non-finite");
    unit(); b[2]=0xf1; expect(2,0,-7); expect(2,16,7);
    unit(); b[3]=184; b[19]=0xf3; expect(3,15,2.5); expect(3,31,14.5);
    unit(); b[3]=56; b[7]=128; b[23]=0xf2; expect(7,15,2.5); expect(7,31,31.5);
    unit(80); b[83]=56; b[15]=0x43; b[79]=0xc0; expect(10,255,7);
    unit(108); b[103]=0xf0; b[107]=0xc0; b[95]=0xc0;
    expect(11,255,-31); b[31]=128; expect(11,255,93);
    unit(); b[6]=1; expect(16,0,-1); expect(16,1,1); expect(16,7,-1);
    unit(); b[64]=255; b[65]=1; b[73]=240; expect(17,255,166.625);
    unit(); b[66]=2; expect(18,1,-1); expect(18,7,-1);
    unit(); expect(19,0,-0.875); b[33]=b[48]=b[49]=255; expect(19,255,13.125);
    unit(); b[2]=240; expect(20,0,-127); expect(20,16,113);
    unit(); b[33]=b[73]=255; b[65]=128; b[81]=240; expect(22,255,-166.625);
    unit(54); b[53]=0xc0; expect(29,0,-0.875);
    b[31]=b[47]=b[54]=255; b[55]=0x3f; expect(29,255,13.125);
    unit(52); b[31]=255; b[47]=255; b[51]=255;
    expect(34,0,-1); expect(34,159,1); expect(34,239,1); expect(34,255,1);
    unit(64); b[63]=128; expect(35,0,-1); expect(35,255,1);
    unit(); b[0]=127; b[1]=0xf7; expect(39,0,6); expect(39,16,-6);
    b[0]=0; b[1]=1; expect(39,0,0x1p-128);
    b[0]=255; reject([&]{at(format(39),b,0);},"non-finite");
    unit(); b[0]=1; b[4]=1; b[3]=56; b[35]=0xf7;
    expect(40,0,0x1p-10); expect(40,55,6); expect(40,63,-6);
    b[0]=126; b[4]=2; expect(40,0,448);
    for (unsigned x : {127u,128u,184u,255u}) {
        b[0]=static_cast<byte>(x);
        reject([&]{at(format(40),b,0);},"non-finite");
    }
    unit(); b[17]=0xe4; expect(42,60,-1); expect(42,63,2);
    b[0]=126; b[1]=254; b[2]=129; b[3]=127; b[4]=255;
    expect(43,0,448); expect(43,1,-448); expect(43,2,-0x1p-9);
    for (int i : {3,4}) reject([&]{at(format(43),b,i);},"non-finite");
    for (auto f:types) {
        check(format(f.id).bytes==f.bytes && f.width && f.bytes, "type geometry");
        auto t=read(file(f.id,f.width));
        check(t.tensor("q").bytes==f.bytes && t.tensor("q").blocks==1,"mixed directory");
    }
    std::cout << "PASS 19 additional formats and mixed directories for all " << std::size(types) << " types\n";
}

void test_raw_codecs() {
    byte b[58]{};
    b[1]=60; b[2]=0x01; b[17]=0x80;
    check(at(format(41),b,0)==1 && at(format(41),b,1)==-1 && at(format(41),b,127)==1,
          "Q1_0 sign order");
    b[33]=0xe4;
    check(at(format(142),b,124)==-1 && at(format(142),b,127)==2,"PQ2_0 byte order");
    std::fill_n(b,58,byte{});
    b[15]=255; b[23]=255; b[25]=255; b[27]=60;
    check(at(format(143),b,0)==-1 && at(format(143),b,79)==1 && at(format(143),b,119)==1 &&
          at(format(143),b,127)==1,"PTQ1_0 lane transitions");
    // Independent vectors from a whole circular integer, including wraparound.
    constexpr double known[6][4]={
        {2.162109375,-0.434814453125,-0.1656494140625,-1.01171875},
        {-0.55859375,0.5185546875,-1.5546875,1.3037109375},
        {0.2315673828125,0.69970703125,0.75537109375,1.3037109375},
        {-0.030792236328125,0.8203125,0.2435302734375,-0.3896484375},
        {1.375,-0.9140625,0.74951171875,-0.3896484375},
        {-0.626953125,0.1416015625,-1.8017578125,-0.3896484375},
    };
    b[0]=0; b[1]=60;
    for (int j=0;j<56;++j) b[j+2]=byte(13*j+71);
    constexpr int positions[]={0,2,64,127};
    for (u32 k=0;k<6;++k)
        for (int j=0;j<4;++j)
            check(at(format(144+k),b,positions[j])==known[k][j],"trellis state or dictionary");
    std::cout << "PASS 9 additional formats including six raw trellis encodings\n";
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
    test_metadata_shard();
    test_extra_formats();
    test_raw_codecs();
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
