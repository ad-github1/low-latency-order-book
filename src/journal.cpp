#include "lob/journal.hpp"

#include <array>
#include <cerrno>
#include <limits>

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

namespace lob {
namespace {
constexpr std::array<unsigned char, 8> magic{'L','O','B','W','A','L','1','\0'};

template <class UInt>
std::array<unsigned char, sizeof(UInt)> encode(UInt value) noexcept {
  std::array<unsigned char, sizeof(UInt)> bytes{};
  for (std::size_t i=0;i<bytes.size();++i) {
    bytes[bytes.size()-i-1]=static_cast<unsigned char>(value&0xffU);
    value=static_cast<UInt>(value>>8U);
  }
  return bytes;
}
template <class UInt>
UInt decode(const unsigned char* bytes) noexcept {
  UInt value{};
  for(std::size_t i=0;i<sizeof(UInt);++i)
    value=static_cast<UInt>((value<<8U)|bytes[i]);
  return value;
}
bool write_all(std::FILE* file, const void* data, std::size_t size) noexcept {
  return std::fwrite(data,1,size,file)==size;
}
bool read_all(std::FILE* file, void* data, std::size_t size) noexcept {
  return std::fread(data,1,size,file)==size;
}
}  // namespace

std::uint32_t crc32c(std::span<const std::byte> data) noexcept {
  std::uint32_t crc=~std::uint32_t{0};
  for(const auto byte:data){crc^=std::to_integer<std::uint8_t>(byte);for(int bit=0;bit<8;++bit)crc=(crc>>1U)^(0x82f63b78U&static_cast<std::uint32_t>(-static_cast<std::int32_t>(crc&1U)));}
  return ~crc;
}

JournalWriter::JournalWriter(const std::string& path):file_(std::fopen(path.c_str(),"wb")) {
  if(file_&&!write_all(file_,magic.data(),magic.size())){std::fclose(file_);file_=nullptr;}
}
JournalWriter::~JournalWriter(){if(file_)std::fclose(file_);}

JournalStatus JournalWriter::append(std::uint64_t sequence,
                                    std::span<const std::byte> payload,
                                    bool durable) noexcept {
  if(!file_)return JournalStatus::IoError;
  if(payload.empty()||payload.size()>std::numeric_limits<std::uint16_t>::max())return JournalStatus::InvalidLength;
  if(has_sequence_&&(last_sequence_==std::numeric_limits<std::uint64_t>::max()||sequence!=last_sequence_+1))return JournalStatus::NonMonotonicSequence;
  const auto seq=encode(sequence);const auto length=encode(static_cast<std::uint32_t>(payload.size()));const auto checksum=encode(crc32c(payload));
  if(!write_all(file_,seq.data(),seq.size())||!write_all(file_,length.data(),length.size())||!write_all(file_,checksum.data(),checksum.size())||!write_all(file_,payload.data(),payload.size()))return JournalStatus::IoError;
  last_sequence_=sequence;has_sequence_=true;
  return durable?flush(true):JournalStatus::Ok;
}

JournalStatus JournalWriter::flush(bool durable) noexcept {
  if(!file_||std::fflush(file_)!=0)return JournalStatus::IoError;
#if defined(__unix__) || defined(__APPLE__)
  if(durable&&::fsync(::fileno(file_))!=0)return JournalStatus::IoError;
#else
  (void)durable;
#endif
  return JournalStatus::Ok;
}

JournalReader::JournalReader(const std::string& path):file_(std::fopen(path.c_str(),"rb")) {
  std::array<unsigned char,8> found{};
  if(!file_){status_=JournalStatus::IoError;return;}
  if(!read_all(file_,found.data(),found.size()))status_=JournalStatus::IoError;
  else if(found!=magic)status_=JournalStatus::BadMagic;
}
JournalReader::~JournalReader(){if(file_)std::fclose(file_);}

JournalStatus JournalReader::next(JournalRecord& record) noexcept {
  if(status_!=JournalStatus::Ok)return status_;
  std::array<unsigned char,16> header{};
  const auto read=std::fread(header.data(),1,header.size(),file_);
  if(read==0&&std::feof(file_))return JournalStatus::End;
  if(read!=header.size())return status_=JournalStatus::IoError;
  const auto sequence=decode<std::uint64_t>(header.data());
  const auto length=decode<std::uint32_t>(header.data()+8);
  const auto checksum=decode<std::uint32_t>(header.data()+12);
  if(length==0||length>std::numeric_limits<std::uint16_t>::max())return status_=JournalStatus::InvalidLength;
  if(has_sequence_&&(last_sequence_==std::numeric_limits<std::uint64_t>::max()||sequence!=last_sequence_+1))return status_=JournalStatus::NonMonotonicSequence;
  record.payload.resize(length);
  if(!read_all(file_,record.payload.data(),record.payload.size()))return status_=JournalStatus::IoError;
  if(crc32c(record.payload)!=checksum)return status_=JournalStatus::ChecksumMismatch;
  record.sequence=sequence;last_sequence_=sequence;has_sequence_=true;
  return JournalStatus::Ok;
}

}  // namespace lob
