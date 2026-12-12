#include <curl/curl.h>

#include <sys/stat.h>

#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>

#include "core/http.h"

namespace podshelf {

namespace {

size_t on_body(char* data, size_t size, size_t count, void* user) {
  auto* body = static_cast<std::string*>(user);
  const size_t n = size * count;
  if (body->size() + n > 32u * 1024u * 1024u) return 0;  // 32 MB cap: feeds can be big, not this big
  body->append(data, n);
  return n;
}

// State of one download, shared with the curl callbacks.
struct DownloadJob {
  CURL* curl = nullptr;
  std::FILE* file = nullptr;
  std::string path;
  uint64_t resume_from = 0;    // bytes already in the file when we asked for the rest
  uint64_t written = 0;        // bytes in the file now
  bool checked_status = false;
  bool write_failed = false;
  bool cancelled = false;
  const Http::Progress* progress = nullptr;
};

size_t on_file_data(char* data, size_t size, size_t count, void* user) {
  auto* job = static_cast<DownloadJob*>(user);
  const size_t n = size * count;
  if (!job->checked_status) {
    job->checked_status = true;
    long status = 0;
    curl_easy_getinfo(job->curl, CURLINFO_RESPONSE_CODE, &status);
    if (status < 200 || status >= 300) return n;  // an error page: read it, write nothing
    if (job->resume_from > 0 && status != 206) {
      // The server ignored the Range and sends everything again: start the file over.
      job->file = std::freopen(job->path.c_str(), "wb", job->file);
      job->resume_from = 0;
      job->written = 0;
      if (!job->file) {
        job->write_failed = true;
        return 0;
      }
    }
  }
  long status = 0;
  curl_easy_getinfo(job->curl, CURLINFO_RESPONSE_CODE, &status);
  if (status < 200 || status >= 300) return n;
  if (std::fwrite(data, 1, n, job->file) != n) {
    job->write_failed = true;  // disk full
    return 0;
  }
  job->written += n;
  return n;
}

int on_file_progress(void* user, curl_off_t dltotal, curl_off_t, curl_off_t, curl_off_t) {
  auto* job = static_cast<DownloadJob*>(user);
  if (!job->progress || !*job->progress) return 0;
  const uint64_t total = dltotal > 0 ? job->resume_from + static_cast<uint64_t>(dltotal) : 0;
  if (!(*job->progress)(job->written, total)) {
    job->cancelled = true;
    return 1;
  }
  return 0;
}

class CurlHttp : public Http {
 public:
  CurlHttp() {
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
  }

  HttpResponse get(const std::string& url, const Headers& headers) override {
    return perform(url, nullptr, headers);
  }

  HttpResponse post_json(const std::string& url, const std::string& json, const Headers& headers) override {
    return perform(url, &json, headers);
  }

  HttpResponse download(const std::string& url, const std::string& path, const Progress& progress) override {
    HttpResponse r;
    DownloadJob job;
    job.path = path;
    job.progress = &progress;
    struct stat st {};
    if (::stat(path.c_str(), &st) == 0 && st.st_size > 0) job.resume_from = static_cast<uint64_t>(st.st_size);
    job.written = job.resume_from;
    job.file = std::fopen(path.c_str(), job.resume_from > 0 ? "ab" : "wb");
    if (!job.file) {
      r.error = "Cannot write the file";
      return r;
    }
    job.curl = curl_easy_init();
    if (!job.curl) {
      std::fclose(job.file);
      r.error = "curl init failed";
      return r;
    }
    CURL* curl = job.curl;
    char errbuf[CURL_ERROR_SIZE] = {};
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    // No overall time limit (episodes can be big), but give up when the connection stalls.
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 512L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "PodShelf/" PODSHELF_VERSION_STRING " (Cardputer Zero)");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_file_data);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &job);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_file_progress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &job);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
    // CURLOPT_RANGE rather than RESUME_FROM: a server without Range support then simply sends the
    // whole file (status 200), which on_file_data handles, instead of curl giving up.
    const std::string range = std::to_string(job.resume_from) + "-";
    if (job.resume_from > 0) curl_easy_setopt(curl, CURLOPT_RANGE, range.c_str());
    const CURLcode rc = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &r.status);
    if (job.file) std::fclose(job.file);
    curl_easy_cleanup(curl);
    if (r.status == 416 && job.resume_from > 0) {
      r.status = 200;  // "Range not satisfiable": the file was already complete
      return r;
    }
    if (job.cancelled) {
      r.status = 0;
      r.error = "Cancelled";
    } else if (job.write_failed) {
      r.status = 0;
      r.error = "Storage is full";
    } else if (rc != CURLE_OK) {
      r.status = 0;
      r.error = errbuf[0] ? errbuf : curl_easy_strerror(rc);
    }
    return r;
  }

 private:
  HttpResponse perform(const std::string& url, const std::string* json, const Headers& headers) {
    HttpResponse r;
    CURL* curl = curl_easy_init();
    if (!curl) {
      r.error = "curl init failed";
      return r;
    }
    curl_slist* list = nullptr;
    for (const auto& [k, v] : headers) list = curl_slist_append(list, (k + ": " + v).c_str());
    if (json) list = curl_slist_append(list, "Content-Type: application/json");
    char errbuf[CURL_ERROR_SIZE] = {};
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 45L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "PodShelf/" PODSHELF_VERSION_STRING " (Cardputer Zero)");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &r.body);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
    if (list) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
    if (json) {
      curl_easy_setopt(curl, CURLOPT_POST, 1L);
      curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json->c_str());
      curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(json->size()));
    }
    const CURLcode rc = curl_easy_perform(curl);
    if (rc == CURLE_OK) {
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &r.status);
    } else {
      r.error = errbuf[0] ? errbuf : curl_easy_strerror(rc);
    }
    if (list) curl_slist_free_all(list);
    curl_easy_cleanup(curl);
    return r;
  }
};

}  // namespace

HttpResponse Http::download(const std::string& url, const std::string& path, const Progress& progress) {
  HttpResponse r = get(url);
  if (!r.ok()) return r;
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << r.body;
  if (!out) {
    r.status = 0;
    r.error = "Storage is full";
  }
  if (progress) progress(r.body.size(), r.body.size());
  r.body.clear();
  return r;
}

Http& default_http() {
  static CurlHttp http;
  return http;
}

std::string describe_failure(const HttpResponse& r) {
  if (r.status == 0) return r.error.empty() ? "Could not connect" : "Could not connect: " + r.error;
  if (r.status == 401 || r.status == 403) return "Not signed in (server said " + std::to_string(r.status) + ")";
  if (r.status == 404) return "Not found (404)";
  return "Server said " + std::to_string(r.status);
}

}  // namespace podshelf
