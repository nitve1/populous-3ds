<p align="center"><a href="README.md">English</a> · <b>Polski</b></p>

# Populous: The Beginning na Nintendo 3DS

Klasyk z 1998 roku jako prawdziwy program na **starego 3DS-a** i **New 3DS-a**. Bez streamingu i bez emulatora PC: kod gry jest przetłumaczony na konsolę, obraz rysuje jej układ graficzny, a sterujesz przyciskami i rysikiem.

<p align="center">
  <img src="docs/img/siege.gif" width="32%" alt="Atak na wioskę">
  <img src="docs/img/lightning.gif" width="32%" alt="Szamanka rzuca piorun">
  <img src="docs/img/turn.gif" width="32%" alt="Obracanie świata">
</p>

> ### Potrzebujesz własnej kopii gry
> W tym repozytorium **nie ma gry** ani gotowego pliku do wgrania. Budujesz go na swoim komputerze z gry, którą masz kupioną. To głównie czekanie: jeden dwuklik i kilka minut.
>
> **Tu ją kupisz:** [GOG](https://www.gog.com/en/game/populous_the_beginning) (na tej wersji powstał port) · [Steam](https://store.steampowered.com/app/2616430/Populous_The_Beginning/) (jeszcze niesprawdzona, patrz [niżej](#czy-wersja-ze-steama-działa))

## Co działa

| | |
|---|---|
| Konsole | stary 3DS i New 3DS, ograne na prawdziwym sprzęcie |
| Płynność | 24 klatki na sekundę w misjach, tyle co oryginał, zmierzone na obu. W dużych bitwach stary 3DS spada do około 18, a chwilami niżej |
| Gra | kampania, samouczek, zapis i wczytywanie, filmy, muzyka, wszystkie dźwięki |
| Dolny ekran | mapa, zaklęcia, budynki, wyznawcy, wiadomości |
| Encyklopedia | najedź na postać albo budynek i wciśnij **B** |
| 3D | eksperymentalne, na suwaku 3D. **Na razie widziane tylko w emulatorze**, więc na starym 3DS-ie może zwalniać |
| Języki | angielski. Polski, jeśli masz polskie teksty, patrz [niżej](#polskie-teksty) |
| Czego nie ma | gry przez sieć i dodatku Undiscovered Worlds |
| Niesprawdzone | 2DS i New 2DS |

<p align="center">
  <img src="docs/img/mission.png" width="32%" alt="Misja">
  <img src="docs/img/encyclopaedia.png" width="32%" alt="Encyklopedia">
  <img src="docs/img/controls.png" width="32%" alt="Strona ze sterowaniem">
</p>

---

# Instalacja krok po kroku

Są trzy części: przygotowanie, budowanie na komputerze, kopiowanie na konsolę. Rób je po kolei.

## Część 1. Przygotowanie

**Na konsoli**

- [ ] 3DS z custom firmware (Luma3DS). Jeśli go nie masz, przejdź od początku do końca poradnik **[3ds.hacks.guide](https://3ds.hacks.guide/)** i wróć tutaj. Dostaniesz tam też **FBI**, czyli program do instalowania gier.
- [ ] Około **600 MB** wolnego miejsca na karcie SD.
- [ ] **Plik dźwięku.** Bez niego gra będzie niema. Robisz to raz:
  1. W menu HOME przytrzymaj **L**, wciśnij **dół** na krzyżaku i wciśnij **SELECT**. Otworzy się menu *Rosalina*.
  2. Wybierz **Miscellaneous options...**
  3. Wybierz **Dump DSP firmware** i wyjdź przyciskiem **B**.

**Na komputerze** (Windows 10 albo 11, około 5 GB wolnego miejsca)

- [ ] **Zainstalowana gra.** Z GOG-a albo Steama, normalnie.
- [ ] **Python.** Pobierz go z [python.org](https://www.python.org/downloads/). W pierwszym oknie instalatora zaznacz **Add python.exe to PATH**, potem kliknij *Install Now*.
- [ ] **devkitPro**, czyli narzędzia do robienia programów na 3DS-a. Pobierz `devkitProUpdater-....exe` z [tej strony](https://github.com/devkitPro/installer/releases). Klikaj *Next*, a przy pytaniu, co zainstalować, sprawdź, czy zaznaczone jest **3DS Development**. Folderu nie zmieniaj (`C:\devkitPro`).

## Część 2. Budowanie na komputerze

1. Na tej stronie kliknij zielony przycisk **Code**, a potem **Download ZIP**.
2. Kliknij pobrany plik prawym przyciskiem, wybierz **Wyodrębnij wszystkie** i wrzuć w proste miejsce, na przykład `C:\populous-3ds`.
3. Wejdź do tego folderu i kliknij dwa razy **`BUILD.bat`**. Jeśli Windows pokaże niebieskie ostrzeżenie, kliknij *Więcej informacji*, a potem *Uruchom mimo to*. Pojawia się przy każdym skrypcie pobranym z internetu.
4. Jeśli zapyta (po angielsku), gdzie jest gra: znajdź jej folder (ten, w którym leży `D3DPopTB.exe`), **przeciągnij ten folder na czarne okno** i wciśnij **Enter**.
   - GOG zwykle instaluje w `C:\GOG Games\`.
   - Steam: prawy przycisk na grze, *Zarządzaj*, *Przeglądaj pliki lokalne*.
5. Poczekaj na napis **Done**. To trwa od 2 do 10 minut. Za pierwszym razem pobierze się też kilka małych dodatków.

Masz teraz nowy folder **`SD`**.

## Część 3. Kopiowanie na konsolę

1. Wyłącz konsolę, wyjmij kartę SD i włóż ją do komputera.
2. Otwórz folder **`SD`**. Skopiuj **wszystko, co jest w środku** (foldery `3ds` i `cias`), prosto na kartę, nie do żadnego innego folderu. Jeśli Windows zapyta o scalenie folderów, zgódź się.

   Karta ma potem wyglądać tak:

   ```
   karta SD
   ├── 3ds
   │   ├── dspfirm.cdc        <- plik dźwięku z części 1
   │   ├── populous.3dsx
   │   └── populous           <- pliki gry (data, levels, Sound, Fmv...)
   ├── cias
   │   └── populous.cia
   └── (to, co było wcześniej)
   ```
3. Włóż kartę z powrotem i włącz konsolę.
4. Uruchom **FBI**, wybierz **SD**, potem **cias**, potem **populous.cia**, potem **Install CIA**. Potwierdź przyciskiem **A**.
5. Wciśnij **HOME**. W menu czeka nowy prezent. Otwórz go i graj.

Pierwsze uruchomienie trwa trochę dłużej, bo gra raz rozpakowuje dźwięki.

---

# Sterowanie

Tę ściągę masz też w grze: menu główne, **CONTROLS** na dolnym ekranie.

| Przycisk | Co robi |
|---|---|
| Gałka | rusza kursorem |
| **A** | wybierz, idź tam, atakuj |
| **B** | odznacz; na postaci albo budynku: encyklopedia |
| **X** | pokaż szamankę |
| **Y** | następna strona na dolnym ekranie |
| **L** / **R** | obracanie świata |
| Krzyżak | przesuwanie mapy |
| **START** | menu |
| **SELECT** | widok całego świata |
| **SELECT** + góra / dół | przybliżanie i oddalanie |
| **SELECT** + **Y** | licznik klatek (włącz / wyłącz) |
| Rysik | dotknij mapy, żeby tam przejść; dotknij zaklęcia albo budynku, wyceluj i wciśnij **A** |

Na stronie z wyznawcami dotknij obrazka, żeby wybrać jednego, albo **przytrzymaj, żeby wybrać wszystkich tego rodzaju**.

<p align="center"><img src="docs/img/3d.gif" width="560" alt="Dwa obrazy widoku 3D na zmianę"><br><sub>To widzą w 3D lewe i prawe oko, tutaj na zmianę.</sub></p>

---

# Gdy coś nie działa

| Co widzisz | Co zrobić |
|---|---|
| Czarne okno od razu znika albo pisze, że nie ma Pythona | Zainstaluj Pythona jeszcze raz i zaznacz **Add python.exe to PATH** |
| *devkitPro was not found* | Zainstaluj devkitPro z zaznaczonym **3DS Development**, w `C:\devkitPro` |
| *is not the version this port was made for* | Zajrzyj do [pytania o Steama](#czy-wersja-ze-steama-działa) |
| Gra jest niema | Zrób krok **Plik dźwięku** z części 1 |
| Gra nie startuje albo ekran jest czarny | Sprawdź, czy na karcie jest `3ds/populous/D3DPopTB.exe`. Częsty błąd to skopiowanie samego folderu `SD` zamiast jego zawartości |
| FBI pokazuje błąd | Sprawdź wolne miejsce na karcie i skopiuj `populous.cia` jeszcze raz |
| W 3D gra zwalnia | Zsuń suwak 3D na dół. Z suwakiem na dole 3D nic nie kosztuje |
| Coś innego | Załóż zgłoszenie w [Issues](../../issues). Napisz, jaką masz konsolę, i dołącz plik `3ds/populous/log.txt` z karty. **Nigdy nie dołączaj plików gry** |

### Czy wersja ze Steama działa?

Nikt jeszcze nie próbował. Port korzysta z dokładnych miejsc w programie gry, więc potrzebuje dokładnie tego programu, na którym powstał (GOG, wersja 1.01). `BUILD.bat` sam to sprawdza i zatrzymuje się, jeśli twój jest inny, więc niczego nie zepsujesz. Masz grę na Steamie? Spróbuj i daj znać w Issues, co wyszło.

### Polskie teksty

W angielskim wydaniu nie ma polskich tekstów, a należą one do wydawcy, więc tu ich nie znajdziesz. Jeśli masz polskie wydanie gry, weź plik `lang07.dat` z jego folderu `language` i skopiuj go na kartę do `3ds/populous/language/`. W menu głównym pojawi się wtedy przycisk **POLSKI**.

### Wyślesz mi gotowy plik?

Niestety nie. Gotowy `.cia` zawiera kod i dźwięki gry, więc rozdawanie go byłoby piractwem. Swojego też nie wrzucaj do sieci.

### Aktualizacja

Pobierz stąd nową wersję, uruchom `BUILD.bat` jeszcze raz i zainstaluj nowy `populous.cia` na stary. Zapisy leżą w `3ds/populous/save` i zostają. W nowym folderze `SD` folder `save` jest pusty, więc niczego nie nadpisze.

---

# Dla ciekawskich

`D3DPopTB.exe` jest raz tłumaczony z x86 na C (*statyczna rekompilacja*) i kompilowany na procesor ARM11, a na wywołania Windowsa i Direct3D odpowiada mała warstwa napisana pod 3DS-a. Najwolniejsze miejsca zastąpił kod pisany ręcznie. Jak to jest zbudowane: [docs/DEVELOPING.md](docs/DEVELOPING.md) (po angielsku).

## Podziękowania

- **[OpenPopTB-MacOS](https://github.com/iagodemacedo/OpenPopTB-MacOS)**, iagodemacedo i współautorzy: rekompilator i warstwa Windowsa, od których zaczął się ten port (MIT). Bez nich nie byłoby wersji na 3DS-a.
- [devkitPro](https://devkitpro.org), libctru i citro3d; [Luma3DS](https://github.com/LumaTeam/Luma3DS); [Azahar](https://github.com/azahar-emu/azahar) do testów; [makerom](https://github.com/3DSGuy/Project_CTR) i [bannertool](https://github.com/carstene1ns/3ds-bannertool) do paczki.
- Zdjęcia konsol z Wikimedia Commons: 3DS, Evan-Amos (domena publiczna), New 3DS (CC0).
- Bullfrog, za grę.

## Sprawy prawne

*Populous: The Beginning* © 1998 Electronic Arts / Bullfrog Productions. To projekt fanowski, niezwiązany z Electronic Arts, Bullfrogiem, GOG-iem, Valve ani Nintendo i przez nich niezatwierdzony. W repozytorium nie ma kodu ani danych gry, jest tylko kilka zrzutów ekranu, żeby pokazać, jak to wygląda. To, co zbudujesz (`SD`, `build3ds`, `gen3ds_d`), pochodzi z twojej kopii: **zachowaj to dla siebie**.

Kod w tym repozytorium jest na [licencji MIT](LICENSE). Licencja nie obejmuje gry ani niczego, co z niej powstało.
