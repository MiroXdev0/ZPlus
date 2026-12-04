#include "Compression.hpp"
#include <zlib.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace zplus::compression {
namespace {
std::vector<std::uint8_t> decode(const std::string& hex) {
    if (hex.size() % 2) throw std::invalid_argument("binary data must be even-length hexadecimal");
    std::vector<std::uint8_t> out; out.reserve(hex.size()/2);
    auto nib=[](char c)->int { if(c>='0'&&c<='9')return c-'0'; if(c>='a'&&c<='f')return c-'a'+10; if(c>='A'&&c<='F')return c-'A'+10; throw std::invalid_argument("invalid hexadecimal input"); };
    for(std::size_t i=0;i<hex.size();i+=2)out.push_back(static_cast<std::uint8_t>((nib(hex[i])<<4)|nib(hex[i+1])));
    return out;
}
std::string encode(const std::vector<std::uint8_t>& bytes) {
    static constexpr char digits[]="0123456789abcdef"; std::string out(bytes.size()*2,'0');
    for(std::size_t i=0;i<bytes.size();++i){out[2*i]=digits[bytes[i]>>4];out[2*i+1]=digits[bytes[i]&15];} return out;
}
int windowBits(const std::string& format) { if(format=="deflate")return -MAX_WBITS; if(format=="zlib")return MAX_WBITS; if(format=="gzip")return MAX_WBITS+16; throw std::invalid_argument("compression format must be deflate, zlib, or gzip"); }
}
std::string compressHex(const std::string& hex,const std::string& format,std::int64_t level) {
    auto input=decode(hex); if(level < -1 || level > 9)throw std::out_of_range("compression level must be -1 through 9");
    z_stream stream{}; const int wb=windowBits(format);
    if(deflateInit2(&stream,static_cast<int>(level),Z_DEFLATED,wb,8,Z_DEFAULT_STRATEGY)!=Z_OK)throw std::runtime_error("cannot initialize compressor");
    struct End { z_stream* s; ~End(){deflateEnd(s);} } end{&stream};
    std::vector<std::uint8_t> out; out.reserve(input.size()/2+64);
    std::array<std::uint8_t,32768> chunk{}; std::size_t offset=0; int status=Z_OK;
    do { const std::size_t count=std::min<std::size_t>(input.size()-offset, std::numeric_limits<uInt>::max());
        stream.next_in=count?input.data()+offset:Z_NULL; stream.avail_in=static_cast<uInt>(count); offset+=count;
        const int flush=offset==input.size()?Z_FINISH:Z_NO_FLUSH;
        do { stream.next_out=chunk.data();stream.avail_out=static_cast<uInt>(chunk.size()); status=deflate(&stream,flush);
            if(status!=Z_OK && status!=Z_STREAM_END)throw std::runtime_error("compression failed");
            out.insert(out.end(),chunk.begin(),chunk.begin()+static_cast<std::ptrdiff_t>(chunk.size()-stream.avail_out));
        } while(stream.avail_out==0);
    } while(status!=Z_STREAM_END);
    return encode(out);
}
std::string decompressHex(const std::string& hex,const std::string& format,std::int64_t outputLimit) {
    auto input=decode(hex); if(outputLimit<0 || outputLimit>1024LL*1024*1024)throw std::out_of_range("decompression limit must be between 0 and 1 GiB");
    z_stream stream{}; if(inflateInit2(&stream,windowBits(format))!=Z_OK)throw std::runtime_error("cannot initialize decompressor");
    struct End { z_stream* s; ~End(){inflateEnd(s);} } end{&stream};
    std::vector<std::uint8_t> out; const std::size_t limit=static_cast<std::size_t>(outputLimit); out.reserve(std::min<std::size_t>(limit, std::max<std::size_t>(32768,input.size()*2)));
    std::array<std::uint8_t,32768> chunk{}; std::size_t offset=0; int status=Z_OK;
    do { if(stream.avail_in==0 && offset<input.size()) { const auto count=std::min<std::size_t>(input.size()-offset,std::numeric_limits<uInt>::max()); stream.next_in=input.data()+offset;stream.avail_in=static_cast<uInt>(count);offset+=count; }
        stream.next_out=chunk.data(); stream.avail_out=static_cast<uInt>(chunk.size()); status=inflate(&stream,Z_NO_FLUSH);
        if(status!=Z_OK && status!=Z_STREAM_END)throw std::invalid_argument(status==Z_BUF_ERROR?"truncated compressed stream":"corrupt compressed stream");
        const std::size_t produced=chunk.size()-stream.avail_out;
        if(produced>limit-out.size())throw std::length_error("decompressed data exceeds configured output limit");
        out.insert(out.end(),chunk.begin(),chunk.begin()+static_cast<std::ptrdiff_t>(produced));
        if(status!=Z_STREAM_END && stream.avail_in==0 && offset==input.size() && produced==0)throw std::invalid_argument("truncated compressed stream");
    } while(status!=Z_STREAM_END);
    if(stream.avail_in!=0 || offset!=input.size())throw std::invalid_argument("compressed input contains trailing data");
    return encode(out);
}
}
