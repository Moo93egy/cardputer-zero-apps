// Prints how ZeroShark decodes each packet of a capture file, to compare with tshark.
//   zeroshark_dump file.pcap            number, protocol, info
//   zeroshark_dump -v file.pcap         plus the details tree and the filter values
//   zeroshark_dump -Y "filter" file.pcap only the packets a display filter keeps
#include <pcap/pcap.h>

#include <cstdio>
#include <cstring>

#include "cap/dissect.h"
#include "cap/filter.h"
#include "cap/packets.h"

using namespace zeroshark::cap;

int main(int argc, char** argv) {
  bool verbose = false;
  const char* yfilter = nullptr;
  int a = 1;
  for (; a < argc && argv[a][0] == '-'; ++a) {
    if (std::strcmp(argv[a], "-v") == 0) verbose = true;
    else if (std::strcmp(argv[a], "-Y") == 0 && a + 1 < argc) yfilter = argv[++a];
  }
  if (a >= argc) {
    std::fprintf(stderr, "usage: zeroshark_dump [-v] file.pcap\n");
    return 2;
  }
  char err[PCAP_ERRBUF_SIZE];
  pcap_t* p = pcap_open_offline(argv[a], err);
  if (!p) {
    std::fprintf(stderr, "%s\n", err);
    return 1;
  }
  const int lt = pcap_datalink(p);
  Filter f;
  if (yfilter) {
    std::string e;
    if (!f.compile(yfilter, lt, e, Filter::Kind::Display)) {
      std::fprintf(stderr, "filter: %s\n", e.c_str());
      return 3;
    }
  }
  pcap_pkthdr* h;
  const u_char* d;
  int n = 0;
  while (pcap_next_ex(p, &h, &d) == 1) {
    ++n;
    if (yfilter) {
      Packet pk;
      pk.number = static_cast<uint64_t>(n);
      pk.len = h->len;
      pk.data.assign(d, d + h->caplen);
      if (!f.match(pk)) continue;
    }
    const Dissection r = dissect(d, h->caplen, h->len, lt, verbose, verbose);
    std::printf("%d\t%s\t%s\n", n, proto_name(r.top), r.info.c_str());
    if (!verbose) continue;
    for (const auto& f : r.fields) std::printf("    %*s%s\n", f.depth * 2, "", f.text.c_str());
    for (const auto& v : r.values)
      if (!v.text.empty()) std::printf("      [%s = %s]\n", v.name.c_str(), v.text.c_str());
  }
  pcap_close(p);
  return 0;
}
