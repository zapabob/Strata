#pragma once
// Explicit Windows transport for one immutable DSV4.1 Engram tensor. Never
// treat a missing file, a model-supplied path, or a generic URL as permission
// to go online. Row addresses are input-dependent and visible to the remote server.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#endif
#endif

namespace strata::engram_hf {
inline constexpr char source[] = "hf:dsv41-1214-q8";
inline constexpr std::uint64_t bytes = 208902215392ULL;
inline constexpr std::uint64_t start = 192;
inline constexpr std::uint64_t second = 104449677888ULL;
inline constexpr std::uint32_t row_bytes = 272;
inline constexpr std::uint64_t rows[] = {384006168ULL, 384016682ULL};
static_assert(start + row_bytes * rows[0] == second && second + row_bytes * rows[1] == bytes);
inline bool valid(std::uint64_t position, std::uint64_t count) noexcept {
    return position >= start && position < bytes && count && count <= 64 * row_bytes &&
           count <= bytes-position && !(count % row_bytes) && !((position-start) % row_bytes)
           && (position >= second || count <= second-position);
}
inline bool exact_range(unsigned status, const std::wstring& header, std::uint64_t position, unsigned count) {
    return status == 206 && count && position < bytes && count <= bytes-position &&
        header == L"bytes " + std::to_wstring(position) + L"-" + std::to_wstring(position+count-1) +
                  L"/" + std::to_wstring(bytes);
}

#ifdef _WIN32
namespace detail {
inline constexpr wchar_t path[] =
    L"/unsloth/DeepSeek-V4.1-Flash-1214-GGUF/resolve/d84dcdef7b153330554f89c54070152486b12b8f/"
    L"engram/DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file";
struct Handle {
    HINTERNET h;
    explicit Handle(HINTERNET value) : h(value) {}
    ~Handle() { if(h) WinHttpCloseHandle(h); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};
inline bool redirect_target(const std::wstring& url, std::wstring& host, std::wstring& target) {
    constexpr wchar_t prefix[] = L"https://";
    if (url.size() >= 16384 || url.compare(0,8,prefix) || url.find_first_of(L"\\\r\n#") != std::wstring::npos)
        return false;
    const auto pos = url.find(L'/',8);
    if (pos == std::wstring::npos || pos < 9) return false;
    const auto h = url.substr(8,pos-8);
    if (h.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789.-") != std::wstring::npos)
        return false;
    auto belongs = [&](const std::wstring& domain) {
        return h.size() > domain.size() && h.compare(h.size()-domain.size(),domain.size(),domain)==0;
    };
    if (h != L"huggingface.co" && !belongs(L".hf.co") && !belongs(L".huggingface.co")) return false;
    host = h;
    target = url.substr(pos);
    return true;
}
inline bool digest_header(std::uint8_t* buf) noexcept {
    // Checked against the 192-byte header of the pinned Q8_0 object.
    constexpr std::uint8_t expected[] = {
        0x91,0x95,0xba,0xb1,0x22,0x5a,0x99,0xb4,0x9f,0x72,0xf0,0x2a,0x04,0xa8,0xf3,0x73,
        0xac,0x45,0x8a,0x95,0x7c,0x2a,0xb5,0x9e,0x77,0xce,0x4a,0xd7,0xc8,0xdc,0xd8,0x8b
    };
    BCRYPT_ALG_HANDLE alg{};
    if (BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0) < 0) return false;
    std::uint8_t out[32]{};
    const auto status=BCryptHash(alg,nullptr,0,buf,static_cast<ULONG>(start),out,32);
    BCryptCloseAlgorithmProvider(alg,0);
    return status >= 0 && !std::memcmp(out,expected,sizeof out);
}
} // namespace detail
#endif

class Reader {
    std::once_flag once_;
    std::atomic<bool> ready_{false};
    std::atomic<std::uint64_t> requests_{0}, received_{0}, failures_{0};
#ifdef _WIN32
    detail::Handle session_{nullptr};
    bool request(std::uint64_t pos, unsigned n, void* out) {
        std::wstring host=L"huggingface.co", target=detail::path;
        const std::wstring headers=L"Range: bytes="+std::to_wstring(pos)+L"-"+std::to_wstring(pos+n-1)+
                                   L"\r\nAccept-Encoding: identity\r\n";
        for (int hop=0;hop<4;++hop) {
            detail::Handle conn(WinHttpConnect(session_.h,host.c_str(),INTERNET_DEFAULT_HTTPS_PORT,0));
            if (!conn.h) return false;
            detail::Handle req(WinHttpOpenRequest(conn.h,L"GET",target.c_str(),nullptr,WINHTTP_NO_REFERER,
                                                  WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_ESCAPE_DISABLE));
            if (!req.h) return false;
            DWORD flags=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_AUTHENTICATION;
            if (!WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&flags,sizeof flags)) return false;
            ++requests_;
            if (!WinHttpSendRequest(req.h,headers.c_str(),DWORD(headers.size()),nullptr,0,0,0) ||
                !WinHttpReceiveResponse(req.h,nullptr)) return false;
            DWORD status=0,len=sizeof(status);
            if (!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                                     nullptr,&status,&len,nullptr)) return false;
            if (status==301 || status==302 || status==307 || status==308) {
                std::wstring loc(16384,L'\0');
                len=DWORD(loc.size()*sizeof(wchar_t));
                if (!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_LOCATION,nullptr,loc.data(),&len,nullptr)) return false;
                loc.resize(len/sizeof(wchar_t));
                if (!detail::redirect_target(loc,host,target)) return false;
                continue;
            }
            wchar_t range[128]{};
            len=sizeof(range);
            if (status!=206 || !WinHttpQueryHeaders(req.h,WINHTTP_QUERY_CONTENT_RANGE,nullptr,range,&len,nullptr)
                || !exact_range(status,range,pos,n)) return false;
            DWORD content_length=0;
            len=sizeof(content_length);
            if (!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_CONTENT_LENGTH|WINHTTP_QUERY_FLAG_NUMBER,
                                    nullptr,&content_length,&len,nullptr) || content_length != n) return false;
            DWORD got=0,used=0;
            while (used<n) {
                if (!WinHttpReadData(req.h,static_cast<std::uint8_t*>(out)+used,n-used,&got) || !got) return false;
                used+=got;
            }
            std::uint8_t extra{};
            if (!WinHttpReadData(req.h,&extra,1,&got) || got) return false;
            received_+=n;
            return true;
        }
        return false;
    }
#endif
public:
    bool open() noexcept {
#ifdef _WIN32
        try {
            std::call_once(once_,[this] {
                session_.h=WinHttpOpen(L"Strata-Engram/1",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                       WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0);
                if (!session_.h || !WinHttpSetTimeouts(session_.h,5000,6000,8000,18000)) return;
                std::uint8_t header[start]{};
                ready_=request(0,sizeof header,header) && detail::digest_header(header);
                if (!ready_) ++failures_;
            });
        } catch (...) { return false; }
#endif
        return ready_;
    }
    bool read(std::uint64_t pos, std::uint64_t n, void* dst) noexcept {
        if (!dst || !valid(pos,n) || !ready_.load()) return false;
#ifdef _WIN32
        try {
            std::array<std::uint8_t,64*row_bytes> tmp{};
            if (request(pos,unsigned(n),tmp.data())) {
                for (size_t b=0;b<n;b+=34)
                    if ((tmp[b+1] & 0x7c) == 0x7c) { ++failures_; return false; }
                std::memcpy(dst,tmp.data(),size_t(n));
                return true;
            }
        } catch (...) {}
#endif
        ++failures_;
        return false;
    }
    auto transfers() const { return requests_.load(); }
    auto received() const { return received_.load(); }
    auto failures() const { return failures_.load(); }
};
inline Reader& reader() { static Reader r; return r; }
} // namespace strata::engram_hf
