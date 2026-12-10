# Hakua / Strata 0.11.15

> To tumaczenie jest streszczeniem. Pelne zmiany znajdziesz w [README po angielsku](README.md).

Fork Straty dla Windows: lokalne czaty, analiza plikow i zadania agentowe.

To wydanie dostarcza_alignacje bias[b] light-cone w silniku - dokladna selekcja ocenia teraz bloki
dokladnie tak jak gesty `qsa_index_kernel` (`sum_h ReLU(dot_h) + bias[b]`), jednostkowo udowodnione
z zerem falszywych negatywow wzgledem biased dense top-K - i opiera je na pelnej kampanii
pomiarowej: drabince glebokosci fresh prefill do 1M na tej maszynie (131K 2.790 / 262K 979 /
524K 1.436 / 1M 1.097 tok/s, niemonotoniczny z platoem od 264K), profilu GPU 27 faz, ktory
zlokalizowal prawdziwe waskie gardlo (odczyty wierszy PLE na 59,2%, a nie indeksator QSA na
0,04%), macierzy A/B trybu I/O i pipeline (wszystkie wolniejsze niz domyslne, zaden nieprzyjety)
oraz ponownego wykorzystania prefix zmierzonego na 89-100x z jego progiem wolnego RAM znalezionym
w logach. Zabezpieczenie rozbieznosci gr_mix juz istnialo. Formalna weryfikacja PhotonMHC zostala
odtworzona na Windows. `releaseQualified` pozostaje false; brak podpisu Authenticode - ta sama
uczciwa podstawa co w kazdym wydaniu tego forka.

## Instalacja i aktualizacja

Zakoncz biezace zadania, zamknij Strate z zasobnika i porownaj sume SHA-256.

[Release files](https://github.com/zapabob/Strata/releases/tag/v0.11.15) - [English](README.md) - [日本語](README.ja.md) - [Poradnik instalacji](docs/HAKUA_INSTALL.md)
