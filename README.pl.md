<p align="center"><a href="README.md">English</a> · <b>Polski</b></p>

<h1 align="center">Populous: The Beginning na Nintendo 3DS</h1>

<p align="center">
  <a href="#jak-to-uruchomić">Jak to uruchomić</a> ·
  <a href="#czego-się-spodziewać">Czego się spodziewać</a> ·
  <a href="#sterowanie">Sterowanie</a> ·
  <a href="#problemy">Problemy</a> ·
  <a href="#jak-to-działa">Jak to działa</a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/wersja-0.2-4c7a5e" alt="wersja: 0.2">
  <img src="https://img.shields.io/badge/dzia%C5%82a%20na-Old%20%2B%20New%203DS-4a7f96" alt="działa na: Old + New 3DS">
  <img src="https://img.shields.io/badge/kod-MIT-6b7280" alt="kod: MIT">
</p>

<p align="center">
  <img src="docs/img/header.webp" width="100%" alt="Populous: The Beginning na Nintendo 3DS">
</p>

Populous: The Beginning z 1998 roku na zwykłym 3DS-ie i New 3DS-ie. Da się przejść całą kampanię, a mapa i zaklęcia są na dolnym, dotykowym ekranie. Gra działa bezpośrednio na konsoli, bez emulatora.

<p align="center">
  <img src="docs/img/siege.gif" width="32%" alt="Atak na wioskę">
  <img src="docs/img/lightning.gif" width="32%" alt="Szamanka rzuca piorun">
  <img src="docs/img/turn.gif" width="32%" alt="Obracanie świata">
</p>

Musisz mieć tę grę na PC. Może być z [GOG-a](https://www.gog.com/en/game/populous_the_beginning) albo ze [Steama](https://store.steampowered.com/app/2616430/Populous_The_Beginning/). Gotowego pliku na 3DS-a nie mogę tu wrzucić, bo w środku byłaby cała gra. Jest za to mały program na Windowsa, który zrobi go z twojej kopii.

## Jak to uruchomić

Potrzebny jest 3DS z custom firmware. Jeśli jeszcze go nie masz, zacznij od poradnika [3ds.hacks.guide](https://3ds.hacks.guide/). Przy okazji zainstalujesz FBI, które przyda się w punkcie 5.

1. Zainstaluj Populousa z GOG-a albo Steama.
2. Wyłącz konsolę i włóż jej kartę SD do komputera. Musi być na niej około 600 MB wolnego miejsca.
3. Pobierz **[Populous3DS.exe](https://github.com/nitve1/populous-3ds/releases/latest/download/Populous3DS.exe)** i go otwórz. Windows może ostrzec przed nieznanym wydawcą, bo plik nie jest podpisany. Kliknij *Więcej informacji*, a potem *Uruchom mimo to*.
4. Kliknij **Utwórz** i poczekaj, aż program skończy.
5. Włóż kartę z powrotem do konsoli i uruchom FBI. Wejdź w SD, potem w `cias`, wybierz `populous.cia` i *Install CIA*.

<p align="center">
  <img src="docs/img/tool-pl.png" width="420" alt="Okno programu Populous3DS.exe">
</p>

Gra czeka w menu HOME, zapakowana jak prezent.

Za pierwszym razem pewnie wyskoczy jeszcze instalator [devkitPro](https://devkitpro.org), czyli darmowych narzędzi do robienia programów na 3DS-a. Klikaj *Next* do samego końca i niczego nie zmieniaj. Pobiera się tego sporo. Potem samo przygotowanie gry trwa kilka minut.

Nie masz pod ręką czytnika kart? Pomiń punkt 2. Program i tak zostawi na pulpicie folder `Populous 3DS`. Są w nim dwa foldery, `3ds` i `cias`. Skopiuj je na kartę, kiedy będzie okazja.

### Jeśli nie ma dźwięku

Programy spoza sklepu Nintendo potrzebują na 3DS-ie jednego dodatkowego pliku, żeby działał dźwięk. Wystarczy zrobić to raz:

1. W menu HOME przytrzymaj L i wciśnij jednocześnie dół na krzyżaku i SELECT.
2. Wejdź w *Miscellaneous options*.
3. Wybierz *Dump DSP firmware*.

## Czego się spodziewać

Gra jest sprawdzona na zwykłym 3DS-ie i na New 3DS-ie. W misjach trzyma 24 klatki na sekundę, tak jak na PC. Przy dużych bitwach zwykły 3DS zwalnia do około 18, a czasem bardziej.

Działa kampania, samouczek, zapisy, filmy, muzyka i dźwięki. Nie ma gry przez sieć ani dodatku Undiscovered Worlds.

Suwak 3D działa, ale na razie sprawdzony jest tylko w emulatorze. Jeśli gra zwolni, wyłącz 3D suwakiem. Na 2DS-ie nikt jeszcze nie próbował.

<p align="center">
  <img src="docs/img/mission.png" width="32%" alt="Misja">
  <img src="docs/img/encyclopaedia.png" width="32%" alt="Encyklopedia">
  <img src="docs/img/controls.png" width="32%" alt="Strona ze sterowaniem w grze">
</p>

## Sterowanie

| Przycisk | Działanie |
|---|---|
| Gałka | ruch kursora |
| A | wybór, ruch, atak |
| B | odznaczenie, a na postaci lub budynku encyklopedia |
| X | skok do szamanki |
| Y | następna strona na dolnym ekranie |
| L / R | obrót świata |
| Krzyżak | przesuwanie mapy |
| START | menu |
| SELECT | widok całego świata |
| SELECT + góra / dół | przybliżanie i oddalanie |
| SELECT + Y | licznik klatek |

Dotknij mapy, żeby przenieść się w dane miejsce. Żeby rzucić zaklęcie albo postawić budynek, dotknij go, wyceluj gałką i wciśnij A. Na stronie z wyznawcami dotknięcie wybiera jednego, a przytrzymanie wszystkich tego rodzaju.

Ta sama ściąga jest w menu głównym gry, pod CONTROLS.

## Problemy

**Program nie widzi mojej gry.** Kliknij *Przeglądaj...* i wskaż folder, w którym leży `D3DPopTB.exe`. Na Steamie kliknij grę prawym przyciskiem i wybierz *Zarządzaj*, a potem *Przeglądaj pliki lokalne*.

**Pojawia się komunikat o innej wersji.** Pasuje tylko ta, którą dziś sprzedają GOG i Steam. Stare wydanie z płyty albo przerobiony plik `.exe` nie zadziałają.

**Nie widzi karty SD.** Szuka tylko kart, które były już w 3DS-ie, żeby nie zapisać niczego na złym dysku. Jeśli twojej nie widać, skopiuj folder z pulpitu ręcznie.

**Gra się nie uruchamia.** Sprawdź, czy na karcie jest `3ds/populous/D3DPopTB.exe`. Przy ręcznym kopiowaniu na kartę mają trafić same foldery `3ds` i `cias`, a nie cały `Populous 3DS`.

**Coś innego.** Napisz w [Issues](../../issues), jaką masz konsolę, i dołącz `3ds/populous/log.txt` z karty. Tylko nie wrzucaj tam plików gry.

**Jak zaktualizować?** Pobierz nowy Populous3DS.exe, uruchom go i zainstaluj nowy plik `.cia` na stary. Zapisy zostaną.

**Da się grać po polsku?** Tak, jeśli masz polskie wydanie. Kliknij w programie *Dodaj...* i wskaż `lang07.dat` z folderu `language` tego wydania. Język przełączysz potem w menu głównym.

## Jak to działa

Program tłumaczy `D3DPopTB.exe` z kodu maszynowego x86 na C i kompiluje wynik na 3DS-a. Windowsa i Direct3D zastępuje warstwa napisana na potrzeby tego portu, a najwolniejsze fragmenty gry są przepisane ręcznie. Więcej, także o budowaniu bez okienka, jest w [docs/DEVELOPING.md](docs/DEVELOPING.md) (po angielsku).

## Podziękowania

Ten port bazuje na projekcie [OpenPopTB-MacOS](https://github.com/iagodemacedo/OpenPopTB-MacOS), którego autorami są iagodemacedo i współtwórcy. Stamtąd pochodzi rekompilator i warstwa Windowsa.

Bardzo pomogły też [devkitPro](https://devkitpro.org), libctru, citro3d, [Luma3DS](https://github.com/LumaTeam/Luma3DS), [Azahar](https://github.com/azahar-emu/azahar), [makerom](https://github.com/3DSGuy/Project_CTR) i [bannertool](https://github.com/carstene1ns/3ds-bannertool). Zdjęcia konsol na stronie ze sterowaniem i na górze tej strony są z Wikimedia Commons (3DS: Evan-Amos, domena publiczna; New 3DS: CC0).

## Prawa

Populous: The Beginning © 1998 Electronic Arts / Bullfrog Productions. To projekt fanowski, który nie ma nic wspólnego z EA, Bullfrogiem, GOG-iem, Valve ani Nintendo. W repozytorium nie ma kodu ani danych gry, są tylko zrzuty ekranu i grafika z obrazka na górze. W plikach, które zrobisz, gra już jest, więc nikomu ich nie wysyłaj.

Kod jest na [licencji MIT](LICENSE). Nie obejmuje ona gry ani niczego, co z niej powstało.
