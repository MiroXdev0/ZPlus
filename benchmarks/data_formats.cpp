#include "Archive.hpp"
#include "Compression.hpp"
#include "DataFormats.hpp"
#include "Xml.hpp"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>

namespace fs = std::filesystem;
template<class F> void measure(const char* name, std::size_t inputBytes, std::size_t iterations, F&& operation) {
    const auto start=std::chrono::steady_clock::now(); std::size_t outputBytes=0;
    for(std::size_t i=0;i<iterations;++i) outputBytes=operation().size();
    const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    std::cout<<name<<",input_bytes="<<inputBytes<<",output_bytes="<<outputBytes<<",iterations="<<iterations<<",total_ms="<<ms<<",startup_included=false\n";
}
int main(){
    const std::string row="alpha,\"text with comma, and quote \"\"\"\n";
    std::string csv;for(int i=0;i<20000;++i)csv+=row;
    const std::string xml=[] {std::string x="<root>";for(int i=0;i<5000;++i)x+="<item id=\""+std::to_string(i)+"\">value &amp; text</item>";return x+="</root>";}();
    std::string hex(2*1024*1024,'a');
    const std::string compressed=zplus::compression::compressHex(hex,"gzip",6);
    measure("csv_parse",csv.size(),8,[&]{return zplus::data::csvParse(csv);});
    const auto rows=zplus::data::csvParse(csv);
    measure("csv_serialize",rows.size(),8,[&]{return zplus::data::csvSerialize(rows);});
    measure("xml_parse_serialize",xml.size(),20,[&]{return zplus::xml::serialize(xml);});
    measure("binary_slice",hex.size()/2,100,[&]{return zplus::data::binarySlice(hex,1024,65536);});
    measure("gzip_compress",hex.size()/2,10,[&]{return zplus::compression::compressHex(hex,"gzip",6);});
    measure("gzip_decompress",compressed.size()/2,10,[&]{return zplus::compression::decompressHex(compressed,"gzip",2*1024*1024);});
    const auto root=fs::temp_directory_path()/"zplus-data-format-benchmark";std::error_code ec;fs::remove_all(root,ec);fs::create_directories(root);
    const auto archive=(root/"run.zip").string();
    measure("zip_create_extract",1024*1024,10,[&]{zplus::archive::add(archive,"payload.bin",std::string(2*1024*1024,'5'),true);zplus::archive::extract(archive,root.string(),"payload.bin",true,1024*1024);std::string out=zplus::archive::read(archive,"payload.bin",1024*1024);return out;});
    fs::remove_all(root,ec);
}
