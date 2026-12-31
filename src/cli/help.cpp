#include "cli/help.hpp"

#include "core/messages.hpp"

namespace memscope {
namespace {

const char* const kEnglish = R"(memscope - C/C++ memory analysis and leak detection

USAGE
  memscope scan   [path | -]                analyze code without running it
  memscope check  <file.cpp...>             compile, run and check a snippet
  memscope run    [options] -- <command>    watch a program live
  memscope attach --pid <n> | --name <name> watch a running service
  memscope report <folder>                  read agent reports
  memscope growth <folder> [later folder]   find what keeps growing in a service

COMMON
  --limit 100MB      memory limit (exit code 2 when exceeded)
  --json <file|->    machine-readable report
  --baseline <json>  compare with an earlier --json report (exit code 5 if worse)
  --tolerance 10%    allowed growth over the baseline (10%)
  --top <n>          rows to list (10)
  --config <file>    settings file (default: nearest .memscope); --no-config
  --lang en|tr       language of the messages
  --ascii            plain characters instead of Braille

WATCHING (run, check, attach)
  --headless         log lines instead of the dashboard (Docker, CI)
  --log-every <s>    log interval (1)
  --interval <ms>    sampling interval (100)
  --duration <s>     stop after this time
  --ignore <text>    skip heap records with this text in the stack
  --log <file>       program output (run, check)
  --kill-on-limit    stop the program at the limit (run, check)
  --no-agent         watch process memory only (run)
  --wait <s>         wait for the process (attach --name)

HEAP (run, check)
  --details          top allocators, temporary allocations, use at the peak
  --guard            detect writes past the end of heap blocks
  --sample 512KB     record a sample only: low overhead, estimates
  --html <file>      report for the browser with a flame graph
  --folded <file>    stacks for flamegraph.pl or speedscope
  --metric <name>    folded value: total, peak, live, lost, temporary

ANALYSIS (scan)
  --depth <n>        component folder depth (2)
  --exclude <text>   skip matching paths
  --disable <rule>   turn a rule off
  --strict           fail on warnings too
  --sarif <file>     report for GitHub code scanning
  --clang            exact type sizes (builds with libclang)
  --compile-commands <folder>  where compile_commands.json is

EXIT CODES
  0 clean   1 error   2 limit exceeded   3 leak   4 program failed
  5 worse than the baseline   6 heap error (double free, mismatch, overflow)
)";

const char* const kTurkish = R"(memscope - C/C++ bellek analizi ve sızıntı tespiti

KULLANIM
  memscope scan   [yol | -]                 kodu çalıştırmadan analiz et
  memscope check  <dosya.cpp...>            kod bloğunu derle, çalıştır, denetle
  memscope run    [seçenekler] -- <komut>   programı canlı izle
  memscope attach --pid <n> | --name <ad>   çalışan servise bağlan
  memscope report <klasör>                  agent raporlarını oku
  memscope growth <klasör> [sonraki klasör] serviste neyin büyüdüğünü bul

ORTAK SEÇENEKLER
  --limit 100MB      bellek sınırı (aşılırsa çıkış kodu 2)
  --json <dosya|->   makine okunur rapor
  --baseline <json>  önceki --json raporuyla karşılaştır (kötüyse çıkış kodu 5)
  --tolerance 10%    önceki rapora göre izin verilen artış (10%)
  --top <n>          listelenecek satır sayısı (10)
  --config <dosya>   ayar dosyası (varsayılan: en yakın .memscope); --no-config
  --lang en|tr       mesaj dili
  --ascii            Braille yerine düz karakter

İZLEME (run, check, attach)
  --headless         panel yerine log satırları (Docker, CI)
  --log-every <sn>   log sıklığı (1)
  --interval <ms>    örnekleme aralığı (100)
  --duration <sn>    bu süre sonunda bitir
  --ignore <metin>   yığınında bu metin geçen heap kayıtlarını atla
  --log <dosya>      programın çıktısı (run, check)
  --kill-on-limit    sınır aşılınca programı durdur (run, check)
  --no-agent         yalnız süreç belleğini izle (run)
  --wait <sn>        süreci bekle (attach --name)

HEAP (run, check)
  --details          en çok ayıranlar, geçici ayırmalar, tepe anı
  --guard            heap bloğunun sonundan taşan yazmaları bul
  --sample 512KB     yalnız örnek kaydet: düşük yük, tahmini sayılar
  --html <dosya>     alev grafikli tarayıcı raporu
  --folded <dosya>   flamegraph.pl ya da speedscope için yığınlar
  --metric <ad>      folded değeri: total, peak, live, lost, temporary

ANALİZ (scan)
  --depth <n>        bileşen klasör derinliği (2)
  --exclude <metin>  yolu eşleşenleri atla
  --disable <kural>  bir kuralı kapat
  --strict           uyarıları da hata say
  --sarif <dosya>    GitHub code scanning raporu
  --clang            kesin tür boyutları (libclang ile derlenmişse)
  --compile-commands <klasör>  compile_commands.json klasörü

ÇIKIŞ KODLARI
  0 temiz   1 hata   2 sınır aşıldı   3 sızıntı   4 program hata verdi
  5 önceki rapordan kötü   6 heap hatası (çift free, eşleşmeyen silme, taşma)
)";

}  // namespace

const char* helpText() { return language() == Language::Turkish ? kTurkish : kEnglish; }

}  // namespace memscope
