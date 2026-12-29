#include "Archive.hpp"
#include "Json.hpp"
#include <zip.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace zplus::archive {
namespace fs=std::filesystem;
namespace {
class Zip {
public:
    Zip(const std::string& path,int flags) { int error=0; value=zip_open(path.c_str(),flags,&error); if(!value) { zip_error_t e; zip_error_init_with_code(&e,error); std::string message=zip_error_strerror(&e); zip_error_fini(&e); throw std::runtime_error("cannot open ZIP archive: "+message); } }
    ~Zip(){ if(value) zip_discard(value); }
    void close(){ if(zip_close(value)!=0){std::string msg=zip_strerror(value);zip_discard(value);value=nullptr;throw std::runtime_error("cannot commit ZIP archive: "+msg);} value=nullptr; }
    zip_t* value=nullptr;
};
std::string safeName(const std::string& raw) {
    if(raw.empty() || raw.size()>4096) throw std::invalid_argument("archive entry name must contain 1 to 4096 bytes");
    std::string name=raw; std::replace(name.begin(),name.end(),'\\','/');
    if(name.front()=='/' || name.rfind("//",0)==0 || (name.size()>1 && name[1]==':')) throw std::invalid_argument("absolute archive entry paths are not allowed");
    std::size_t start=0; while(start<=name.size()){auto end=name.find('/',start);auto part=name.substr(start,end==std::string::npos?end:end-start);
        if(part==".." || part=="." || part.find(':')!=std::string::npos)throw std::invalid_argument("unsafe archive entry path");
        if(end==std::string::npos)break;start=end+1;}
    return name;
}
std::vector<unsigned char> decode(const std::string& hex) { if(hex.size()%2)throw std::invalid_argument("archive data must be even-length hexadecimal"); std::vector<unsigned char> b; b.reserve(hex.size()/2); auto n=[](char c){if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;throw std::invalid_argument("invalid hexadecimal archive data");}; for(std::size_t i=0;i<hex.size();i+=2)b.push_back(static_cast<unsigned char>((n(hex[i])<<4)|n(hex[i+1])));return b; }
std::string encode(const std::vector<unsigned char>& b){static constexpr char d[]="0123456789abcdef";std::string o(b.size()*2,'0');for(std::size_t i=0;i<b.size();++i){o[2*i]=d[b[i]>>4];o[2*i+1]=d[b[i]&15];}return o;}
zip_int64_t locate(zip_t* z,const std::string& name){auto i=zip_name_locate(z,name.c_str(),ZIP_FL_ENC_GUESS);if(i<0)throw std::out_of_range("ZIP entry was not found: "+name);return i;}
std::vector<unsigned char> readEntry(zip_t* z,zip_uint64_t index,std::int64_t limit){if(limit<0||limit>1024LL*1024*1024)throw std::out_of_range("archive entry limit must be between 0 and 1 GiB");zip_stat_t st;zip_stat_init(&st);if(zip_stat_index(z,index,0,&st)!=0)throw std::runtime_error("cannot inspect ZIP entry");if(!(st.valid&ZIP_STAT_SIZE)||st.size>static_cast<zip_uint64_t>(limit))throw std::length_error("ZIP entry exceeds configured size limit");if((st.valid&ZIP_STAT_COMP_SIZE)&&st.size>1024*1024&&(!st.comp_size||st.size/st.comp_size>1000))throw std::length_error("ZIP entry exceeds 1000:1 expansion ratio");zip_file_t* f=zip_fopen_index(z,index,0);if(!f)throw std::runtime_error("cannot read ZIP entry");std::vector<unsigned char> out;out.reserve(static_cast<std::size_t>(st.size));unsigned char chunk[32768];while(true){auto n=zip_fread(f,chunk,sizeof(chunk));if(n<0){std::string e=zip_file_strerror(f);zip_fclose(f);throw std::runtime_error("ZIP entry read failed: "+e);}if(n==0)break;if(static_cast<std::uint64_t>(n)>static_cast<std::uint64_t>(limit)-out.size()){zip_fclose(f);throw std::length_error("expanded ZIP entry exceeds configured size limit");}out.insert(out.end(),chunk,chunk+n);}if(zip_fclose(f)!=0)throw std::runtime_error("ZIP entry CRC or close validation failed");if(out.size()!=st.size)throw std::runtime_error("ZIP entry size does not match archive metadata");return out;}
bool contained(const fs::path& root,const fs::path& target){auto r=root.begin(),t=target.begin();for(;r!=root.end();++r,++t)if(t==target.end()||*r!=*t)return false;return true;}
}
std::string list(const std::string& path){Zip z(path,ZIP_RDONLY);if(zip_get_num_entries(z.value,0)>100000)throw std::length_error("archive contains more than 100000 entries");zplus::json::Value::Array result;for(zip_uint64_t i=0;i<zip_get_num_entries(z.value,0);++i){zip_stat_t s;zip_stat_init(&s);if(zip_stat_index(z.value,i,0,&s)!=0)throw std::runtime_error("cannot inspect ZIP metadata");zplus::json::Value::Object o;o.emplace_back("name",zplus::json::Value{std::string(s.name?s.name:"")});o.emplace_back("size",zplus::json::Value{static_cast<double>(s.size)});o.emplace_back("compressedSize",zplus::json::Value{static_cast<double>(s.comp_size)});result.push_back(zplus::json::Value{std::move(o)});}return zplus::json::serialize(zplus::json::Value{std::move(result)});}
std::string read(const std::string& path,const std::string& raw,std::int64_t limit){const auto name=safeName(raw);Zip z(path,ZIP_RDONLY);return encode(readEntry(z.value,static_cast<zip_uint64_t>(locate(z.value,name)),limit));}
void add(const std::string& path,const std::string& raw,const std::string& hex,bool overwrite){
    const auto name=safeName(raw);
    auto bytes=decode(hex);
    if(bytes.size()>1024ULL*1024*1024)throw std::length_error("ZIP entry exceeds 1 GiB input limit");
    fs::path parentArchivePath(path);
    if(parentArchivePath.has_parent_path()){
        std::error_code directoryError;
        fs::create_directories(parentArchivePath.parent_path(),directoryError);
        if(directoryError)throw std::filesystem::filesystem_error(
            "cannot create ZIP parent directory",parentArchivePath.parent_path(),directoryError);
    }
    std::error_code existsError;
    const bool exists=fs::exists(fs::path(path),existsError);
    if(existsError)throw std::filesystem::filesystem_error("cannot inspect ZIP archive path",fs::path(path),existsError);
    if(!exists){
        fs::path archivePath(path);
        if(archivePath.has_parent_path()){
            std::error_code directoryError;
            fs::create_directories(archivePath.parent_path(),directoryError);
            if(directoryError)throw std::filesystem::filesystem_error(
                "cannot create ZIP parent directory",archivePath.parent_path(),directoryError);
        }
        static constexpr unsigned char emptyZipEnd[22]={
            'P','K',5,6,
            0,0, 0,0, 0,0, 0,0,
            0,0,0,0, 0,0,0,0,
            0,0
        };
        std::ofstream initialize(path,std::ios::binary|std::ios::trunc);
        if(!initialize)throw std::runtime_error("cannot create ZIP archive");
        initialize.write(reinterpret_cast<const char*>(emptyZipEnd),
                         static_cast<std::streamsize>(sizeof(emptyZipEnd)));
        if(!initialize)throw std::runtime_error("failed to initialize ZIP archive");
        initialize.close();
    }
    Zip z(path,ZIP_CREATE);
    auto existing=zip_name_locate(z.value,name.c_str(),ZIP_FL_ENC_GUESS);
    if(existing>=0&&!overwrite)throw std::runtime_error("ZIP entry already exists");
    auto* source=zip_source_buffer(z.value,bytes.data(),bytes.size(),0);
    if(!source)throw std::runtime_error("cannot allocate ZIP entry source");
    zip_int64_t index=existing>=0
        ? zip_file_replace(z.value,static_cast<zip_uint64_t>(existing),source,ZIP_FL_ENC_UTF_8)
        : zip_file_add(z.value,name.c_str(),source,ZIP_FL_ENC_UTF_8);
    if(index<0){zip_source_free(source);throw std::runtime_error(std::string("cannot add ZIP entry: ")+zip_strerror(z.value));}
    z.close();
}
bool remove(const std::string& path,const std::string& raw){const auto name=safeName(raw);Zip z(path,ZIP_CREATE);auto i=zip_name_locate(z.value,name.c_str(),ZIP_FL_ENC_GUESS);if(i<0)return false;if(zip_delete(z.value,static_cast<zip_uint64_t>(i))!=0)throw std::runtime_error("cannot remove ZIP entry");z.close();return true;}
void extract(const std::string& path,const std::string& destination,const std::string& raw,bool overwrite,std::int64_t entryLimit){const auto name=safeName(raw);Zip z(path,ZIP_RDONLY);auto i=static_cast<zip_uint64_t>(locate(z.value,name));zip_stat_t st;zip_stat_init(&st);if(zip_stat_index(z.value,i,0,&st)!=0)throw std::runtime_error("cannot inspect ZIP entry");zip_uint8_t opsys=0;zip_uint32_t attributes=0;if(zip_file_get_external_attributes(z.value,i,0,&opsys,&attributes)==0&&opsys==ZIP_OPSYS_UNIX){const auto mode=(attributes>>16)&0170000;if(mode==0120000)throw std::invalid_argument("symbolic-link ZIP entries are not extracted");}auto bytes=readEntry(z.value,i,entryLimit);fs::path root=fs::weakly_canonical(fs::absolute(destination));fs::path target=(root/fs::path(name)).lexically_normal();if(!contained(root,target))throw std::invalid_argument("ZIP entry escapes extraction destination");for(auto p=target.parent_path();p!=root&&contained(root,p);p=p.parent_path()){std::error_code ec;if(fs::exists(p,ec)&&fs::is_symlink(fs::symlink_status(p,ec)))throw std::invalid_argument("symlink path in extraction destination is not allowed");}std::error_code ec;fs::create_directories(target.parent_path(),ec);if(ec)throw std::filesystem::filesystem_error("cannot create extraction directory",target.parent_path(),ec);if(fs::exists(target)&&!overwrite)throw std::runtime_error("extraction target already exists");auto temp=target;temp+=L".zp-tmp";{std::ofstream out(temp,std::ios::binary|std::ios::trunc);if(!out)throw std::runtime_error("cannot create extracted file");out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));if(!out){out.close();fs::remove(temp,ec);throw std::runtime_error("failed writing extracted file");}}if(overwrite)fs::rename(temp,target,ec);else{fs::create_hard_link(temp,target,ec);if(!ec)fs::remove(temp,ec);}if(ec){fs::remove(temp,ec);throw std::filesystem::filesystem_error("cannot commit extracted file",target,ec);}}
}
