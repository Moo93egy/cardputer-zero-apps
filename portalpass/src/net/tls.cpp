#include "net/tls.h"

#include <openssl/asn1.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/sha.h>
#include <openssl/x509.h>

#include <cstdio>
#include <ctime>
#include <memory>

namespace portalpass::net {
namespace {

std::string common_name(X509_NAME* name) {
  if (!name) return "";
  char buf[256] = {};
  if (X509_NAME_get_text_by_NID(name, NID_commonName, buf, sizeof(buf)) > 0) return buf;
  // No CN: the one-line form.
  char* line = X509_NAME_oneline(name, nullptr, 0);
  std::string out = line ? line : "";
  OPENSSL_free(line);
  return out;
}

}  // namespace

std::string base64(const unsigned char* data, size_t n) {
  static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = uint32_t(data[i]) << 16;
    if (i + 1 < n) v |= uint32_t(data[i + 1]) << 8;
    if (i + 2 < n) v |= data[i + 2];
    out += tbl[(v >> 18) & 63];
    out += tbl[(v >> 12) & 63];
    out += i + 1 < n ? tbl[(v >> 6) & 63] : '=';
    out += i + 2 < n ? tbl[v & 63] : '=';
  }
  return out;
}

CertInfo describe_certificate(const std::string& pem) {
  CertInfo info;
  std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size())), BIO_free);
  if (!bio) return info;
  std::unique_ptr<X509, decltype(&X509_free)> cert(PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr), X509_free);
  if (!cert) return info;

  unsigned char md[EVP_MAX_MD_SIZE];
  unsigned int md_len = 0;
  if (!X509_digest(cert.get(), EVP_sha256(), md, &md_len)) return info;
  char hex[4];
  for (unsigned int i = 0; i < md_len; ++i) {
    std::snprintf(hex, sizeof(hex), "%02X", md[i]);
    if (i) info.fingerprint += ':';
    info.fingerprint += hex;
  }

  unsigned char* spki = nullptr;
  const int spki_len = i2d_PUBKEY(X509_get0_pubkey(cert.get()), &spki);
  if (spki_len <= 0) return info;
  unsigned char hash[SHA256_DIGEST_LENGTH];
  SHA256(spki, static_cast<size_t>(spki_len), hash);
  OPENSSL_free(spki);
  info.pin = "sha256//" + base64(hash, sizeof(hash));

  info.subject = common_name(X509_get_subject_name(cert.get()));
  info.issuer = common_name(X509_get_issuer_name(cert.get()));
  std::tm tm{};
  if (ASN1_TIME_to_tm(X509_get0_notAfter(cert.get()), &tm) == 1) {
    char date[40];
    std::snprintf(date, sizeof(date), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    info.not_after = date;
  }
  info.ok = true;
  return info;
}

}  // namespace portalpass::net
