# Hakua / Strata 0.11.12

> To tumaczenie jest streszczeniem. Pelne zmiany znajdziesz w [README po angielsku](README.md).

Fork Straty dla Windows: lokalne czaty, analiza plikow i zadania agentowe.

To wydanie czyni zapisane pomiary benchmarkow pelnoprawna czescia aplikacji desktopowej: host
udostepnia rejestr wynikow (`/api/benchmarks`, pojedynczy plik, sparowane statystyki dwoch
plikow), a nowy ekran Benchmarks wymienia pomiary, pokazuje statystyki sparowane (sparowany
test t, dz Cohena, 95% CI) i eksportuje widok do JSON lub CSV. To samo wydanie wzmacnia naglowki
hosta (strona z tokenem niczego nie ramkuje i niczym nie jest ramkowana: XFO DENY, CSP
`frame-ancestors 'none'`, nosniff, no-referrer, COOP same-origin), a liczby sparowanej ewaluacji
w stylu RULER trafiaja do [PR #8925](https://github.com/Niko1221/Strata/pull/8925) (igly pulowane:
4,25 s -> 2,15 s, p = 0.0078, dz = 0.80, ~1.98x). Sciezka flagi `strata launch --hp-lightcone`
zostala zweryfikowana end-to-end. `releaseQualified` pozostaje false; brak podpisu Authenticode -
ta sama uczciwa podstawa co w kazdym wydaniu tego forka.

## Instalacja i aktualizacja

Pliki instalatora ponizej pozostaja z 0.11.11 - to wydanie to zrodlo i tag; nastepny build
instalatora przejmie nowy host. Zakoncz biezace zadania, zamknij Strate z zasobnika i porownaj
sume SHA-256.

{links} - [Poradnik instalacji](docs/HAKUA_INSTALL.md)
