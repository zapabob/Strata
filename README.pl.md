# Hakua / Strata

[English](README.md) · [日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português (Brasil)](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Uruchom model AI na swoim PC, zadawaj pytania w **Chat** i obserwuj użycie pamięci oraz szybkość generowania w **Monitor**. Inne aplikacje mogą łączyć się przez lokalne API zgodne z OpenAI lub Anthropic.

[Pobieranie](https://github.com/zapabob/Strata/releases) · [Informacje o wydaniu v0.17.0](_docs/RELEASE_NOTES_v0.17.0.md) · [Rozwiązywanie problemów](docs/TROUBLESHOOTING.md)

## Nowości w v0.17.0

- **4-tokenowa interpolacja hiperboliczna + HorizonKV `SBOX-8` Sparse O(1) KV + `SalienceNeedleVault`**: Zamknięta interpolacja hiperboliczna wyrównana fazowo dla bloków 4-tokenowych (`Z_4` / `M_4`, błąd **4,41×10⁻¹⁰** wobec **2,17×10⁻²** dla centroidu), 4-drożny bank O(1) `SalienceNeedleVault` dla dokładnych faktów w środku kontekstu oraz rzadki wybór o stałym budżecie `QBox × KBox` (`SBOX-8`, MIT HorizonKV) z pierścieniem INT8 w pamięci RAM (`ri=16`, **0 B** przyrostu VRAM na RTX 3080 i RTX 5060 Ti).

- **Pełna 3-stronna synchronizacja z upstream (`Niko1221/Strata` v0.2.44 / silnik 0.1.96)**: Natywny **Hy4.1-Flash GGUF** dla 4 producentów (CUDA / HIP / Metal / SYCL, DFly2.1 + Vision, 30×512 SWA ring KV, kontekst 4K–1M, `--parallel`), optymalizacje CUDA Stage 1 i 2 dla **NemoChonk GSQ-RCO** oraz poprawki pobierania TUI/CLI przy pełnym zachowaniu funkcji Hakua.
- **DSV4.1 Engram (N-gram) w GUI i CLI (GLM-5.4, Meta Glimmer i Qwen4)**: Pełne podpięcie `DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file` oraz tabel BF16 w silnikach C++, GUI (`NativeSettings`) i CLI (`--engram-dtype`, `--dsv41-shard3` / `--ngram-table`, `--engram-corr`).
- **Wyszukiwanie O(1) + ukrywanie odczytu w Prefill**: 4-drożna pamięć podręczna O(1) + stały wątek roboczy + nieblokujący strumień CUDA H2D ukrywają **100,0%** opóźnienia odczytu Engram za GEMM warstwy 0 (**0 µs** oczekiwania, **512/512** trafień, zgodność co do bitu na RTX 3080 i RTX 5060 Ti).
- **Cleanroom MIT CUDA 13.5 / C++20 i Oracle GGUF (`tools/`)**: Warstwa programowa **MXFP4/NVFP4** dla RTX 3080 (`sm_86`) (**201,5 / 279,1 GB/s** Decode, **69,9 TFLOPS** Prefill), **GPU Soft-MCU** (**6,92×–8,09×**), **Hierarchical O(1) KV**, RTX 3080 FP16-accum (**105,8 TFLOPS**) i zaktualizowany **Oracle GGUF**.

## Wybór pakietu dla Windows x64

Wersja desktopowa v0.17.0 nie jest podpisana. Przed aktualizacją wykonaj kopię rozmów i ustawień. Najpierw sprawdź [wymagania sprzętowe](docs/AI_REFERENCE.md) i [rozmiary modeli](docs/MODELS.md). Sterownik GPU i wagi modeli pobierane są osobno.

| Pakiet | Uruchomienie |
| --- | --- |
| `Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip` | Rozpakuj wszystko do krótkiej ścieżki lokalnej, zamknij Strata i uruchom `Start-Strata.cmd`. |
| `Strata-0.19.0-windows-x64-setup.exe` | Uruchom instalator dla swojego konta Windows, a następnie otwórz Strata. |
| `Strata-0.19.0-windows-x64-portable.zip` | Rozpakuj do nowego folderu i otwórz `Strata\strata-desktop.exe`. |

Przed otwarciem pakietu pobierz `SHA256SUMS` z tego samego wydania. W folderze pobranych plików uruchom w PowerShell odpowiednie polecenie i porównaj całą wartość **Hash** z wpisem dla tej nazwy pliku.

```powershell
Get-FileHash .\Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip -Algorithm SHA256
Get-FileHash .\Strata-0.19.0-windows-x64-setup.exe -Algorithm SHA256
Get-FileHash .\Strata-0.19.0-windows-x64-portable.zip -Algorithm SHA256
```

## Ubuntu 24.04 x86_64

Pakiety dla Ubuntu nie są częścią wydania v0.17.0; zbuduj je na Ubuntu 24.04 za pomocą `tools/release/build_ubuntu.py`. Archiwum All-in-One dla Ubuntu zawiera interfejs przeglądarkowy, Node, Control oraz oba silniki CUDA 13.5. Zainstaluj zgodny sterownik NVIDIA i pobierz archiwum oraz `SHA256SUMS` z tego samego wydania. Uruchom te polecenia w folderze pobranych plików.

```sh
archive=Strata-All-in-One-v0.17.0-ubuntu-x86_64-cuda135.tar.gz
grep -F "  $archive" SHA256SUMS | sha256sum --check --strict - &&
mkdir strata-0.17.0 &&
tar -xzf "$archive" -C strata-0.17.0 &&
./strata-0.17.0/start-strata.sh
```

Otwórz `http://127.0.0.1:8791` na tym PC. Podczas korzystania ze Strata pozostaw otwarty terminal. Naciśnij w nim Ctrl+C, aby zatrzymać serwer. Model pobierz osobno.

## Rozpocznij rozmowę

1. W samodzielnym instalatorze lub przenośnym ZIP otwórz **Settings → Update engine**, aby pobrać silnik dla swojej karty GPU. W każdej wersji wybierz zgodny model w **Models**. W **Settings** zmienisz ustawienia modelu lub [rozłożysz pracę na kilka kart GPU](docs/MULTI_GPU.md).
2. W **Chat** wyślij krótkie pytanie. W przypadku pytań o obrazy wybierz model obsługujący obraz i otwórz **+ → Take a photo**. Poczekaj na podgląd, zanim naciśniesz **Capture**. Jeśli kamera nie działa, spróbuj **Flip camera**. Zdjęcie zostanie dołączone jako JPEG.
3. Sprawdź w **Monitor** użycie pamięci i historię zapytań. Aby połączyć inną aplikację, otwórz **Serving** i skopiuj adres punktu końcowego. Pozostaw `127.0.0.1`, jeśli dostęp ma być możliwy tylko z tego PC.

## Uruchom testy regresji interfejsu

Użyj Node 24.22.3 oraz Edge lub Chromium. W folderze `app/host` uruchom w PowerShell poniższe polecenia.

```powershell
npm ci
npm run typecheck
npm run build
node tests/browser/camera-capture.mjs
node tests/browser/hakua-nav-regression.mjs
npm run serve
```

Pozostaw host uruchomiony. W drugim terminalu w folderze `app/host` uruchom `node scripts/pw-real-e2e.mjs`. Ustaw `STRATA_URL`, jeśli host używa adresu innego niż `http://127.0.0.1:8791`.

Playwright sprawdza Chat, Models, Settings, Monitor i Serving, a także czat Hakua i przechwytywanie z kamery z symulowanym strumieniem wideo. Prawdziwe wnioskowanie na GPU wymaga osobnej weryfikacji. Zobacz [eksperymentalne testy CUDA dla GLM-5.4](engine/tests/glm54/README.md). Samo sprawdzenie pakietu DFlash2 nie potwierdza dekodowania spekulatywnego.

[Terminal](docs/TERMINAL_LAUNCH.md) · [Instalacja ze źródeł](docs/SOURCE_INSTALL.md) · [Pierwotny Strata](https://github.com/Niko1221/Strata) · [Licencja MIT](LICENSE)

Licencje modeli obowiązują oddzielnie.
