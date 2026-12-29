# Hakua / Strata

[English](README.md) · [日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Português do Brasil](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Korzystaj z modelu językowego na swoim komputerze w oknie **Chat**, w terminalu lub przez lokalne API. Do modeli obsługujących obrazy możesz przesyłać zdjęcia. **Monitor** pokazuje zużycie pamięci oraz osobno szybkość przetwarzania wejścia i generowania tekstu. Porównuj wyniki przy tym samym modelu, tekście, limicie kontekstu, trybie generowania propozycji i temperaturze.

[Wydania](https://github.com/zapabob/Strata/releases) · [Informacje o v0.20.0](https://github.com/zapabob/Strata/releases/tag/v0.20.0) · [Sprzęt i modele](docs/AI_REFERENCE.md) · [Rozwiązywanie problemów](docs/TROUBLESHOOTING.md)

## Pierwsze kroki w Windows x64

Przed skorzystaniem z poniższych łączy sprawdź, czy na liście wydań jest **v0.20.0**. Wybierz jeden pakiet. Pliki dla Windows nie mają podpisu cyfrowego. Sterownik NVIDIA i wagi modelu pobierz osobno.

| Pakiet | Zastosowanie |
| --- | --- |
| [`Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip) | **Aplikacja i silniki CUDA 13.5.** Zamknij Strata, wypakuj całość do lokalnego folderu o krótkiej ścieżce i uruchom `Start-Strata.cmd`. Przy pierwszym starcie powstanie kopia dla twojego konta. |
| [`Strata-0.20.0-windows-x64-setup.exe`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-0.20.0-windows-x64-setup.exe) | **Aktualizacja aplikacji.** Zrób kopię rozmów i ustawień, zamknij Strata i wskaż obecny folder instalacji. Silnik zainstaluj osobno. |
| [`Strata-0.20.0-windows-x64-portable.zip`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-0.20.0-windows-x64-portable.zip) | **Aplikacja przenośna.** Wypakuj całe archiwum do nowego folderu i uruchom `strata-desktop.exe`. Silnik zainstaluj osobno. |
| [`Strata-glimmer-v0.20.0-windows-x64-cuda135.exe`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-glimmer-v0.20.0-windows-x64-cuda135.exe) | **Sam silnik Muse-Glimmer.** Do skonfigurowanego środowiska CUDA. Przy pierwszej instalacji wybierz pakiet All-in-One. |

Przed otwarciem pliku porównaj jego pełną sumę SHA-256 z wpisem dla tej samej nazwy w pliku [`SHA256SUMS`](https://github.com/zapabob/Strata/releases/download/v0.20.0/SHA256SUMS) z tego wydania. Poniższe polecenie PowerShell sprawdza archiwum All-in-One.

```powershell
Get-FileHash .\Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip -Algorithm SHA256
```

## Pierwsza rozmowa

1. W **Models** wybierz zgodny model lub zaimportuj lokalny plik GGUF. Sprawdź ilość wolnej pamięci na każdej karcie graficznej oraz w pamięci RAM komputera.
2. Wyślij krótkie pytanie w **Chat**. Aby dołączyć obraz, wybierz w **Settings** model obsługujący obrazy i odpowiedni dla niego projektor.
3. Aby połączyć inną aplikację, skopiuj adres i identyfikator modelu z **Serving**. Do użytku wyłącznie na tym komputerze pozostaw `127.0.0.1`.

## Pliki GGUF o mieszanej precyzji w wersji 0.20.0

Dekoder Universal zbudowany za pomocą CMake odczytuje **37 formatów zapisu tensorów**. Plik z oznaczeniem `Q4_K_M` w nazwie może również zawierać tensory `Q6_K`. Program sprawdza typ, wymiary i zakres bajtów każdego tensora w części pliku, która go zawiera.

Niezależny dekoder FP64 sprawdza próbki zapisanych wag. Ten test nie mierzy różnicy względem wag sprzed kwantyzacji. Do uruchomienia modelu potrzebny jest też silnik obsługujący jego architekturę i przekształcenia. Modele Gyro lub Prism stosujące obrót wektorów aktywacji wymagają odpowiedniego silnika specjalizowanego.

Zmiany z [wersji 0.2.45 projektu Strata](https://github.com/Niko1221/Strata/releases/tag/v0.2.45) umożliwiają eksport wyników testów wydajności do PNG. W zintegrowanym silniku opcja `--tp 0` dzieli Muse-Glimmer na warstwy. W [porównaniu z implementacją Strata i FP64](engine/tests/muse_glimmer/strata_oracle/README.md) sprawdziliśmy kod Hakua w C11, C++20 i CUDA 13.5 dla 37 formatów względem FP64 i dla 26 względem wersji Strata na CPU.

[Formaty i ograniczenia](engine/src/universal_gguf/ORACLE_LAYERS.md) · [Powtórzenie testu FP64](engine/tests/muse_glimmer/FP64_AUDIT.md)

## Terminal

Jeśli polecenie `strata` jest dostępne w PATH, pierwszy wiersz wyświetli plan startu Muse-Glimmer z wyłączoną funkcją Engram, bez uruchamiania wnioskowania. Drugi pokaże stan serwera.

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype off
strata launch --status
```

### Muse-Glimmer i Q4D4

Do zwykłej pracy pozostaw **DSV4.1 Engram source** w ustawieniach modelu w pozycji **Off**. Dla lokalnej tabeli wybierz **Local Q8_0**. Dopiero **Hugging Face Q8_0 (range reads)** pobiera wybrane wiersze przez HTTPS z określonej rewizji. Usługa widzi pozycje wierszy zależne od wpisanego tekstu.

Użyj jednej sesji i adaptera mHC zgodnego z Muse. Jeśli adapter nie zawiera mapy Q4D4 z kolejnością łączenia tokenów, podaj ją oddzielnie. Zastąp przykładowe nazwy ścieżkami do swoich plików, aby wyświetlić plan trybu online.

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype hf-q8 --engram-corr "muse-adapter.gguf" --q4d4-map "muse.q4d4"
```

Sprawdź w planie, czy program pobierze model lub silnik. Usuń `--plan` dopiero przy uruchamianiu. Aby wyłączyć Engram, pomiń obie opcje plików i uruchom z `--engram-dtype off`.

### Ustawienia eksperymentalne

- **Muse resident KV (BasinKV)** jest domyślnie wyłączony. `--resident-kv all` ocenia wszystkie dostępne strony, a `--resident-kv rotate256` sprawdza do 256 stron na głowę uwagi w każdym kroku. Oba tryby korzystają z mechanizmu rzadkiej uwagi i historii INT8 w pamięci RAM komputera. Odpowiedzi mogą się różnić, a zużycie RAM rośnie z długością kontekstu. Ustaw jedną sesję i KV w trybie Auto lub FP16. Wyłącz generowanie propozycji, wyprzedzanie tekstu i indeks QSA. Porównaj wynik z `--resident-kv off`.
- **Wybór na podstawie stożka świetlnego** i **mieszanie reszt za pomocą macierzy podwójnie stochastycznych** są domyślnie aktywne odpowiednio w zgodnych warstwach QSA i warstwach czterostrumieniowych. Aby wyłączyć obie funkcje, dodaj `--hp-lightcone off --hp-residual off`.

### QSA indexer

[`MGQSA001`](docs/MUSE_MOE4.md#qsa-indexer) i `SFQSA002` to dwa odrębne formaty opcjonalnego indeksu. Silnik `strata-glimmer` przyjmuje `--qsa-index FILE`. Dla `SFQSA002` użyj jednej sesji bez generowania propozycji ani wyprzedzania tekstu. Porównaj tę samą treść z `--qsa-index off`.

## Kompilacja i weryfikacja

W głównym folderze repozytorium wykonaj `python tools/check`. W `app/host` uruchom kolejno `npm ci`, `npm run typecheck`, `npm test` i `npm run build`. Osobno sprawdź interfejs w przeglądarce i wnioskowanie na GPU.

[Terminal](docs/TERMINAL_LAUNCH.md) · [Instalacja ze źródeł](docs/SOURCE_INSTALL.md) · [Wiele kart GPU](docs/MULTI_GPU.md) · [Projekt źródłowy Strata](https://github.com/Niko1221/Strata) · [Licencja MIT](LICENSE)

Wagi modeli i dołączone biblioteki mają oddzielne licencje.
