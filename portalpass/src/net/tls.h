#pragma once

#include <string>

namespace portalpass::net {

struct TlsPolicy {
  // Pinned key ("sha256//<base64 of the SPKI hash>") of a certificate the person accepted. When set, the
  // normal check is skipped and only this exact key is accepted.
  std::string pinned_key;
};

// What the person sees before trusting a self-signed certificate.
struct CertInfo {
  bool ok = false;
  std::string fingerprint;  // SHA-256 of the certificate, "AB:CD:..."
  std::string pin;          // "sha256//<base64>" of the public key, for CURLOPT_PINNEDPUBLICKEY
  std::string subject;      // CN
  std::string issuer;       // CN
  std::string not_after;    // "2027-01-31"
};

// Reads a PEM certificate. ok is false when it cannot be read.
CertInfo describe_certificate(const std::string& pem);

// Applies a TlsPolicy to a CURL easy handle.
void apply_tls(void* curl_handle, const TlsPolicy& tls);

std::string base64(const unsigned char* data, size_t n);

}  // namespace portalpass::net
