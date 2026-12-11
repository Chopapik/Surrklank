#!/usr/bin/env python3
"""Export a step-by-step hand-soldering guide for a board as one HTML page.

Run with KiCad's Python (it needs pcbnew):

  KIPY=/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/Current/bin/python3
  $KIPY hardware/tools/export_assembly.py fdd|actuator|mainboard|panel [output.html]

Writes hardware/fabrication/assembly/surrklank-<board>-assembly.html by default.
The page draws the board from the .kicad_pcb (front tracks, pads, drill holes,
front silkscreen plotted by kicad-cli) and highlights the parts of each step;
soldered steps are drawn as placed bodies. Progress is kept per physical board
in the viewer's localStorage. The step order and notes are written below per
board; part values, packages and positions come from the PCB, so a regenerated
board keeps the guide correct as long as the references stay the same.

The guide text is Polish because it is an
operator sheet for the bench, not project documentation.
"""
import html
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import pcbnew

HARDWARE = Path(__file__).resolve().parent.parent
KICAD_CLI = "/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli"
BOARDS = {"fdd": ("fdd-module", "Moduł FDD"), "actuator": ("actuator-module", "Moduł aktuatorów"),
          "mainboard": ("mainboard", "Płyta główna"), "panel": ("panel", "Panel")}

PACKAGES = [  # footprint name fragment -> short package name shown in the guide
    ("SOIC-20W", "SOIC-20 szeroka (7,5 mm)"), ("SOIC-16", "SOIC-16 (3,9 mm)"),
    ("SOT-223", "SOT-223"), ("R_Array_Convex_4x0603", "drabinka 4 × 0603"),
    ("C_1206", "1206"), ("C_0805", "0805"), ("R_0805", "0805"),
    ("LED_0603", "0603"), ("R_0603", "0603"),
    ("IDC-Header_2x08", "IDC 2 × 8 (16 pin)"), ("IDC-Header_2x20", "IDC 2 × 20 (40 pin, IDE)"),
    ("PinHeader_1x06", "goldpin 1 × 6"), ("PinHeader_1x02", "goldpin 1 × 2 + zworka"),
    ("KF301_1x02", "KF301, 2 pola"), ("KF301_1x04", "KF301, 4 pola"),
    ("SOIC-28W", "SOIC-28 szeroka (7,5 mm)"), ("SOT-23", "SOT-23"),
    ("IDC-Header_2x05", "IDC 2 × 5 (10 pin)"), ("B2B-XH", "JST-XH 2 pin"), ("B4B-XH", "JST-XH 4 pin"),
    ("B6B-XH", "JST-XH 6 pin"), ("PinSocket_1x04", "gniazdo żeńskie 1 × 4"),
    ("CP_Radial_D10", "elektrolit 10 mm"), ("DRV8833_Module", "moduł DRV8833 na pinach 2 × 6"),
    ("ESP32_DevKitC", "2 × gniazdo żeńskie 1 × 19"), ("LED_D3.0mm", "LED 3 mm"), ("SW_PUSH_6mm", "przycisk 6 mm"),
]
MARKINGS = {  # (value, package fragment) -> what is printed on the part
    ("74HC595", ""): "HC595", ("74HC165", ""): "HC165", ("74LVC244A", ""): "LVC244A",
    ("AMS1117-3.3", ""): "AMS1117-3.3", ("1k", "R_0603"): "102 lub 01B",
    ("470u 16V", ""): "pasek z minusami = minus", ("*", "LED_D3.0mm"): "dłuższa nóżka = anoda",
    ("MCP23017-E/SO", ""): "MCP23017", ("MMBT3904", ""): "1A (lub 1AM)",
    ("100n", ""): "brak (trzymaj w taśmie)", ("10u", ""): "brak (trzymaj w taśmie)",
    ("22u", ""): "brak (trzymaj w taśmie)", ("LED", ""): "kreska / kropka = katoda",
}

# Step order: flat SMD parts first (ICs before their neighbours, so the iron reaches
# every pin), through-hole connectors last, with measurements between stages so a
# fault is found before more parts hide it. kind: part | test | info.
POWER = {"+5V": "#e4002b", "+3V3": "#ff9f1a", "GND": "#111111"}
PANEL_POWER = {"+3V3": "#ff9f1a", "GND": "#111111"}
MAIN_POWER = {"/ATX_5VSB": "#e4002b", "/ESP_5V": "#c2185b", "/ESP_3V3": "#ff9f1a", "GND": "#111111"}
STEPS = {"fdd": [
    dict(kind="info", stage="Przed startem", title="Przygotuj stanowisko i sprawdź gołą płytkę",
         refs=["J5", "C7"], nets={"+5V": "#e4002b", "+3V3": "#ff9f1a", "GND": "#111111"}, body=[
        "Potrzebne: topnik (żel lub pisak), cienka cyna 0,5 mm, plecionka do rozlutowywania, pęseta, lupa lub telefon z zoomem, multimetr, alkohol izopropylowy do mycia.",
        "Grot: ścięty 2–3 mm, około 330–350 °C dla cyny ołowiowej (około 30 °C więcej dla bezołowiowej).",
        "<b>Pady GND mają pełne połączenie z wylewką</b> na obu warstwach (bez mostków termicznych), więc ciepło szybko ucieka: przy padach GND trzymaj grot dłużej albo podnieś temperaturę.",
        "Na gołej płytce zmierz rezystancję między +5V a GND (pola J5) i między +3V3 a GND (pola C7). Ma nie być zwarcia. Kolory padów na rysunku: czerwony +5V, pomarańczowy +3V3, czarny GND.",
    ]),
    dict(kind="part", stage="1. Zasilanie", title="Stabilizator 3,3 V", refs=["U6"], pin1=True, body=[
        "Pocynuj jedno małe pole, połóż układ pęsetą, przygrzej tę nóżkę i wyrównaj. Dopiero potem pozostałe nóżki i duża zakładka.",
        "Zakładka (pin 2, +3V3) jest duża: topnik, grot przyłożony do pola obok zakładki, trzymaj aż cyna wpłynie pod spód.",
    ]),
    dict(kind="part", stage="1. Zasilanie", title="Kondensatory stabilizatora", refs=["C6", "C7"], body=[
        "C6 = 10 µF (0805, wejście 5 V), C7 = 22 µF (1206, wyjście 3,3 V). Kondensatory ceramiczne nie mają nadruku ani biegunowości: wyjmuj z taśmy dopiero przy lutowaniu, żeby ich nie pomylić.",
    ]),
    dict(kind="part", stage="1. Zasilanie", title="Dioda zasilania 3,3 V", refs=["R5", "D5"], pin1=True, led="smd", body=[
        "R5 = 1 kΩ (0603). D5 to czerwona dioda 0603: <b>katoda na niebieski pad</b> (pad 1, GND).",
        "Katodę LED 0603 zwykle oznacza zielona kreska lub kropka na wierzchu albo strzałka pod spodem. W razie wątpliwości: multimetr w trybie diody, czerwony przewód na anodzie, dioda słabo zaświeci.",
    ]),
    dict(kind="part", stage="1. Zasilanie", title="Złącze zasilania", refs=["J5"], body=[
        "KF301, 2 pola, otworami na przewody na zewnątrz płytki, zgodnie z nadrukiem (+5V i GND opisane obok).",
        "Przylutuj jeden pin, sprawdź, czy złącze leży płasko, potem drugi. Pin GND potrzebuje więcej ciepła.",
    ]),
    dict(kind="test", stage="1. Zasilanie", title="Pomiar: czy jest 3,3 V", refs=["J5", "C7", "D5", "U6"],
         nets={"+5V": "#e4002b", "+3V3": "#ff9f1a", "GND": "#111111"}, body=[
        "Bez zasilania: zmierz rezystancję +5V–GND i +3V3–GND. Zwarcie (prawie 0 Ω) = szukaj mostka, nie podłączaj zasilania.",
        "Podaj 5 V na J5: najlepiej z zasilacza z ograniczeniem prądu (około 100 mA). Nie używaj tu zasilacza ATX: łatwo podpiąć żółty przewód 12 V.",
        "Na polach C7 ma być 3,3 V ± 0,1 V, D5 świeci, AMS1117 nie grzeje się. Zapisz wynik w PRE-ORDER-CHECKS.md, punkt 7.",
    ]),
    dict(kind="part", stage="2. Układy scalone", title="Bufor wejściowy", refs=["U1"], pin1=True, body=[
        "74LVC244A w szerokiej obudowie SOIC-20. <b>Pin 1 (kropka lub wcięcie na układzie) na niebieski pad.</b>",
        "Przylutuj dwa przeciwległe narożne piny, sprawdź pod lupą, czy wszystkie nóżki leżą na padach, potem reszta: topnik i przeciąganie kropli cyny wzdłuż rzędu albo pin po pinie. Mostki zdejmij plecionką z topnikiem.",
    ]),
    dict(kind="part", stage="2. Układy scalone", title="Rejestry wyjściowe 74HC595", refs=["U2", "U3", "U4"], pin1=True, body=[
        "Trzy jednakowe układy z napisem HC595. <b>Pin 1 na niebieski pad.</b> Lutuj tak jak U1.",
    ]),
    dict(kind="part", stage="2. Układy scalone", title="Rejestr wejściowy 74HC165", refs=["U5"], pin1=True, body=[
        "<b>Ta sama obudowa co 74HC595.</b> Przeczytaj napis na układzie: tu ma być HC165. Pin 1 na niebieski pad.",
    ]),
    dict(kind="part", stage="2. Układy scalone", title="Kondensatory odsprzęgające", refs=["C1", "C2", "C3", "C4", "C5"], body=[
        "100 nF (0805), po jednym przy każdym układzie. Bez biegunowości.",
    ]),
    dict(kind="test", stage="2. Układy scalone", title="Pomiar po układach scalonych", refs=["J5", "C7", "U1", "U2", "U3", "U4", "U5"],
         nets={"+5V": "#e4002b", "+3V3": "#ff9f1a", "GND": "#111111"}, body=[
        "Obejrzyj wszystkie nóżki pod lupą: mostki, nóżki nieprzylutowane, kulki cyny.",
        "Bez zasilania: +3V3–GND bez zwarcia. Potem 5 V na J5: 3,3 V na C7, żaden układ się nie grzeje, prąd spoczynkowy kilka mA (diody LED mogą świecić przypadkowo, to nic złego).",
    ]),
    dict(kind="part", stage="3. Drabinki rezystorowe", title="Drabinki 10 kΩ na wejściu", refs=["RN1", "RN2"], body=[
        "Drabinki 4 × 10 kΩ, napis 103. Bez biegunowości. Pola są blisko siebie: mało cyny, dużo topnika.",
    ]),
    dict(kind="part", stage="3. Drabinki rezystorowe", title="Drabinki 33 Ω na wyjściu", refs=["RN3", "RN4"], body=[
        "Napis <b>330</b> (33 Ω), nie pomyl z 103.",
    ]),
    dict(kind="part", stage="3. Drabinki rezystorowe", title="Drabinki 10 kΩ przy stacjach", refs=[f"RN{i}" for i in range(10, 18)], body=[
        "Osiem drabinek 10 kΩ (napis 103), podciągnięcia linii stacji do 3,3 V.",
    ]),
    dict(kind="part", stage="3. Drabinki rezystorowe", title="Drabinki 4,7 kΩ", refs=["RN18", "RN19"], body=[
        "Napis <b>472</b> (4,7 kΩ), podciągnięcia TRACK0 i WP. Ostatnie dwie drabinki w rzędzie.",
    ]),
    dict(kind="part", stage="4. Diody kontrolne", title="Rezystory diod", refs=["R1", "R2", "R3", "R4"], body=[
        "1 kΩ (0603), napis 102 lub 01B.",
    ]),
    dict(kind="part", stage="4. Diody kontrolne", title="Diody kontrolne łańcucha", refs=["D1", "D2", "D3", "D4"], pin1=True, led="smd", body=[
        "Czerwone LED 0603, <b>katoda na niebieski pad</b> (GND), tak jak D5. D1–D3 pokazują wyjście U2–U4, D4 sygnał powrotny 74HC165.",
    ]),
    dict(kind="part", stage="5. Złącza", title="Złącze testowe", refs=["J11"], pin1=True, body=[
        "Goldpin 1 × 6: 3V3, DATA, CLK, LATCH, koniec łańcucha, GND. Krótsze końce pinów w płytkę.",
    ]),
    dict(kind="part", stage="5. Złącza", title="Złącza taśmy (wejście i wyjście)", refs=["J1", "J2"], pin1=True, body=[
        "Gniazda IDC 2 × 8 z obudową. <b>Wycięcie (klucz) obudowy ustaw tak jak na nadruku</b>; trójkąt na obudowie = pin 1 = kwadratowy (niebieski) pad.",
        "Przylutuj dwa przeciwległe narożne piny, dociśnij złącze, żeby leżało płasko, dopiero potem resztę. Piny GND (parzyste) grzej dłużej.",
    ]),
    dict(kind="part", stage="5. Złącza", title="Złącza stacji dyskietek (IDE)", refs=["J3", "J4"], pin1=True, body=[
        "Gniazda IDC 2 × 20. Klucz według nadruku, pin 1 na kwadratowy pad. J3 = stacje 1–2, J4 = stacje 3–4.",
        "Lutuj tak jak J1: najpierw dwa narożne piny, sprawdź, czy złącze leży płasko.",
    ]),
    dict(kind="test", stage="6. Kontrola", title="Kontrola końcowa", refs=["J1", "J2", "J3", "J4", "J5", "J11"], body=[
        "Umyj topnik alkoholem izopropylowym i obejrzyj całą płytkę pod lupą.",
        "Jeszcze raz: +5V–GND i +3V3–GND bez zwarcia, 3,3 V na C7 po podaniu 5 V na J5.",
        "Dalej: test łańcucha <code>BUS TEST ON</code> (docs/FIRMWARE.md, Bring-up chain test): D1–D3 migają 0,5 Hz na zmianę. Dopiero potem stacje dyskietek. Drugą płytkę lutuj, gdy pierwsza przejdzie test.",
    ]),
],
"actuator": [
    dict(kind="info", stage="Przed startem", title="Przygotuj stanowisko i sprawdź gołą płytkę",
         refs=["J5", "C7"], nets=POWER, body=[
        "Narzędzia i temperatura jak przy module FDD. <b>Pady GND mają pełne połączenie z wylewką</b> (bez mostków termicznych): przy GND grzej dłużej.",
        "Na gołej płytce zmierz rezystancję +5V–GND (pola J5) i +3V3–GND (pola C7). Ma nie być zwarcia.",
    ]),
    dict(kind="part", stage="1. Zasilanie", title="Stabilizator 3,3 V", refs=["U6"], pin1=True, body=[
        "Pocynuj jedno małe pole, przylutuj nóżkę, wyrównaj, potem reszta. Dużą zakładkę (pin 2, +3V3) grzej z topnikiem, aż cyna wpłynie pod spód.",
    ]),
    dict(kind="part", stage="1. Zasilanie", title="Kondensatory stabilizatora", refs=["C6", "C7"], body=[
        "C6 = 10 µF (0805), C7 = 22 µF (1206). Bez nadruku i biegunowości: wyjmuj z taśmy dopiero przy lutowaniu.",
    ]),
    dict(kind="part", stage="1. Zasilanie", title="Dioda zasilania 3,3 V", refs=["R5", "D5"], pin1=True, led="smd", body=[
        "R5 = 1 kΩ (0603). D5: <b>katoda na niebieski pad</b> (GND). W razie wątpliwości sprawdź diodę multimetrem w trybie diody.",
    ]),
    dict(kind="part", stage="1. Zasilanie", title="Złącze zasilania silników", refs=["J5"], body=[
        "KF301, 4 pola: +5V, +5V, GND, GND (opisane na nadruku obok złącza). Otwory na przewody w stronę lewej krawędzi płytki.",
        "Prąd silników idzie dwoma przewodami na biegun, więc wkręcaj oba +5V i oba GND. Piny GND grzej dłużej.",
    ]),
    dict(kind="part", stage="1. Zasilanie", title="Kondensator 470 µF", refs=["C8"], pin1=True, mark="plus (+)", body=[
        "Elektrolit 470 µF 16 V. <b>Biegunowy: nóżka + (dłuższa) na niebieski pad</b>, pasek z minusami na obudowie w stronę padu GND.",
        "Odwrotnie wlutowany elektrolit może wybuchnąć po podaniu zasilania: sprawdź dwa razy przed lutowaniem.",
    ]),
    dict(kind="test", stage="1. Zasilanie", title="Pomiar: 5 V i 3,3 V", refs=["J5", "C7", "C8", "D5", "U6"], nets=POWER, body=[
        "Bez zasilania: +5V–GND i +3V3–GND bez zwarcia (elektrolit chwilę się ładuje, więc wskazanie rośnie).",
        "Podaj 5 V na J5 (czerwone przewody na +5V, czarne na GND), najlepiej z zasilacza z ograniczeniem prądu. Na każdym biegunie +5V dokładnie 5 V. <b>12 V oznacza żółty przewód ATX: odłącz natychmiast.</b> To punkt 6 w PRE-ORDER-CHECKS.md.",
        "Na polach C7 3,3 V ± 0,1 V, D5 świeci, AMS1117 nie grzeje się (punkt 7).",
    ]),
    dict(kind="part", stage="2. Układy scalone", title="Bufor wejściowy", refs=["U1"], pin1=True, body=[
        "74LVC244A, szeroka SOIC-20. <b>Pin 1 (kropka lub wcięcie) na niebieski pad.</b> Dwa narożne piny, kontrola pod lupą, potem reszta. Mostki zdejmij plecionką z topnikiem.",
    ]),
    dict(kind="part", stage="2. Układy scalone", title="Rejestry wyjściowe 74HC595", refs=["U2", "U3", "U4"], pin1=True, body=[
        "Trzy układy HC595, pin 1 na niebieski pad.",
    ]),
    dict(kind="part", stage="2. Układy scalone", title="Rejestr wejściowy 74HC165", refs=["U5"], pin1=True, body=[
        "<b>Ta sama obudowa co 74HC595:</b> przeczytaj napis, tu ma być HC165.",
    ]),
    dict(kind="part", stage="2. Układy scalone", title="Kondensatory odsprzęgające", refs=["C1", "C2", "C3", "C4", "C5"], body=[
        "100 nF (0805), po jednym przy każdym układzie.",
    ]),
    dict(kind="test", stage="2. Układy scalone", title="Pomiar po układach scalonych", refs=["J5", "C7", "U1", "U2", "U3", "U4", "U5"], nets=POWER, body=[
        "Lupa: mostki i nieprzylutowane nóżki. Bez zasilania +3V3–GND bez zwarcia; po podaniu 5 V na C7 dalej 3,3 V i nic się nie grzeje.",
    ]),
    dict(kind="part", stage="3. Drabinki rezystorowe", title="Drabinki 10 kΩ na wejściu", refs=["RN1", "RN2"], body=[
        "Napis 103. Bez biegunowości; mało cyny, dużo topnika.",
    ]),
    dict(kind="part", stage="3. Drabinki rezystorowe", title="Drabinki 33 Ω na wyjściu", refs=["RN3", "RN4"], body=[
        "Napis <b>330</b>, nie pomyl z 103.",
    ]),
    dict(kind="part", stage="3. Drabinki rezystorowe", title="Drabinki przy sterownikach", refs=["RN10", "RN11"], body=[
        "RN10 = 100 kΩ (napis <b>104</b>, ściąga EEP do GND), RN11 = 10 kΩ (napis 103, podciąga ULT do 3,3 V). Nie zamień ich miejscami.",
    ]),
    dict(kind="part", stage="4. Diody kontrolne", title="Rezystory diod", refs=["R1", "R2", "R3", "R4"], body=[
        "1 kΩ (0603), napis 102 lub 01B.",
    ]),
    dict(kind="part", stage="4. Diody kontrolne", title="Diody kontrolne łańcucha", refs=["D1", "D2", "D3", "D4"], pin1=True, led="smd", body=[
        "LED 0603, <b>katoda na niebieski pad</b> (GND). D1–D3 pokazują wyjścia rejestrów, D4 sygnał powrotny 74HC165.",
    ]),
    dict(kind="part", stage="5. Złącza", title="Złącze testowe", refs=["J11"], pin1=True, body=[
        "Goldpin 1 × 6: 3V3, DATA, CLK, LATCH, koniec łańcucha, GND.",
    ]),
    dict(kind="part", stage="5. Złącza", title="Złącza taśmy (wejście i wyjście)", refs=["J1", "J2"], pin1=True, body=[
        "IDC 2 × 8 z obudową. <b>Klucz (wycięcie) jak na nadruku</b>, trójkąt na obudowie na kwadratowy pad. Najpierw dwa narożne piny, sprawdź, czy leży płasko.",
    ]),
    dict(kind="part", stage="5. Złącza", title="Złącza silników", refs=["J6", "J7", "J8", "J9"], pin1=True, body=[
        "JST-XH 4 pin. Ścianka z wypustkami ustawiona tak jak na nadruku, pin 1 (OUT1) na niebieski pad. Lutuj na płasko, z dociśniętym złączem.",
    ]),
    dict(kind="test", stage="6. Sterowniki DRV8833", title="Pomiar przed modułami DRV8833", refs=["J5", "C8", "C7"], nets=POWER, body=[
        "Ostatni moment, w którym zwarcie nie uszkodzi sterowników. Podaj 5 V na J5: oba bieguny +5V po 5 V, na C7 3,3 V.",
        "Opcjonalnie: wgraj firmware i zrób test łańcucha <code>BUS TEST ON</code> (D1–D3 migają na zmianę), zanim wlutujesz moduły.",
    ]),
    dict(kind="part", stage="6. Sterowniki DRV8833", title="Moduły DRV8833", refs=["M1", "M2", "M3", "M4"], pin1=True, mark="pin 1 (EEP)", body=[
        "Moduły lutujesz na stałe na listwach goldpin. Wsuń listwy krótszym końcem w płytkę, nałóż moduł elementami do góry i przylutuj piny od spodu płytki i od góry modułu.",
        "<b>Pin EEP modułu na niebieski pad.</b> Wyjścia OUT1–OUT4 wypadają po stronie złączy silników (dolna krawędź), a IN1–IN4, VCC i GND po stronie rejestrów.",
        "Możesz wlutować mniej niż cztery moduły: puste gniazdo nie przeszkadza.",
    ]),
    dict(kind="test", stage="7. Kontrola", title="Kontrola końcowa", refs=["J1", "J2", "J5", "J6", "J7", "J8", "J9", "J11"], body=[
        "Umyj topnik alkoholem izopropylowym, obejrzyj płytkę pod lupą.",
        "Bez zasilania +5V–GND i +3V3–GND bez zwarcia. Po podaniu 5 V: 3,3 V na C7.",
        "Dalej test łańcucha <code>BUS TEST ON</code>, potem jeden silnik naraz z pomiarem prądu (PRE-ORDER-CHECKS.md, punkt 10).",
    ]),
],
"mainboard": [
    dict(kind="info", stage="Przed startem", title="Przygotuj stanowisko i sprawdź gołą płytkę",
         refs=["J1", "C2", "C1"], nets=MAIN_POWER, body=[
        "Narzędzia i temperatura jak przy modułach. Pady GND mają pełne połączenie z wylewką: przy GND grzej dłużej.",
        "Na gołej płytce zmierz rezystancję +5VSB–GND (pola J1), ESP_5V–GND (C1) i ESP_3V3–GND (C2). Ma nie być zwarcia.",
    ]),
    dict(kind="part", stage="1. Drobne SMD", title="Tranzystory", refs=["Q1", "Q2"], body=[
        "MMBT3904 (SOT-23), napis zwykle 1A lub 1AM. Obudowa pasuje tylko w jednym ustawieniu: jedna nóżka po jednej stronie, dwie po drugiej. Najpierw pojedyncza nóżka.",
    ]),
    dict(kind="part", stage="1. Drobne SMD", title="PWR_OK i sterowanie ATX", refs=["R1", "R2", "R3", "R4"], body=[
        "Rezystory 0805, każdy inny: sprawdź napis przed lutowaniem. R1/R2 to dzielnik PWR_OK do GPIO36, R3/R4 sterują tranzystorem Q1 (PS_ON#).",
    ]),
    dict(kind="part", stage="1. Drobne SMD", title="Rezystory magistrali i panelu", refs=["R5", "R6", "R7", "R8", "R9", "R10", "R11"], body=[
        "R5/R6 = 1 kΩ (powrót Q165), R7/R8 = 2,2 kΩ (podciągnięcia I2C panelu), R9 = 1 kΩ i R10 = 470 Ω (diody panelu), R11 = 1 kΩ (baza Q2).",
    ]),
    dict(kind="part", stage="1. Drobne SMD", title="Kondensatory", refs=["C1", "C2", "C3"], body=[
        "C1 = 10 µF (zasilanie ESP), C2 = 100 nF (3,3 V ESP), C3 = 100 nF (przycisk). Bez nadruku: wyjmuj z taśmy pojedynczo.",
    ]),
    dict(kind="part", stage="1. Drobne SMD", title="Drabinki 10 kΩ", refs=["RN1", "RN2", "RN3"], body=[
        "Napis 103: podciągnięcia i ściągnięcia linii magistrali.",
    ]),
    dict(kind="part", stage="1. Drobne SMD", title="Drabinki 33 Ω", refs=["RN4", "RN5", "RN6", "RN7"], body=[
        "Napis <b>330</b>: rezystory szeregowe na wyjściach do taśm.",
    ]),
    dict(kind="test", stage="1. Drobne SMD", title="Pomiar po SMD", refs=["J1", "C1", "C2"], nets=MAIN_POWER, body=[
        "Lupa: mostki przy SOT-23 i drabinkach. Rezystancja +5VSB–GND, ESP_5V–GND i ESP_3V3–GND bez zwarcia.",
    ]),
    dict(kind="part", stage="2. Złącza", title="Zworka i przycisk ATX", refs=["JP1", "J4"], body=[
        "JP1: goldpin 1 × 2 na zworkę 5VSB_EN. J4: JST-XH 2 pin na przycisk zasilania, ścianka z wypustkami jak na nadruku.",
    ]),
    dict(kind="part", stage="2. Złącza", title="Złącze ATX", refs=["J1"], body=[
        "KF301, 4 pola: GND, PS_ON#, +5VSB, PWR_OK (opisane na nadruku). Otwory na przewody w stronę dolnej krawędzi płytki. Pin GND grzej dłużej.",
    ]),
    dict(kind="part", stage="2. Złącza", title="Złącza taśm i panelu", refs=["J2", "J3", "J6"], pin1=True, body=[
        "J2 = taśma do modułów FDD, J3 = taśma do modułów aktuatorów (oba IDC 2 × 8), J6 = panel (IDC 2 × 5).",
        "<b>Klucz (wycięcie) jak na nadruku</b>, trójkąt na obudowie na kwadratowy pad. Najpierw dwa narożne piny, sprawdź, czy złącze leży płasko.",
    ]),
    dict(kind="part", stage="2. Złącza", title="Gniazda ESP32", refs=["A1"], pin1=True, mark="pin 1 (3V3 ESP32)", body=[
        "Dwa gniazda żeńskie 1 × 19. <b>Nałóż je na piny ESP32 i dopiero tak wstaw w płytkę</b>: rozstaw rzędów (24,85 mm) i równoległość ustawią się same.",
        "Przylutuj skrajne piny obu gniazd, wyjmij ESP32 i dolutuj resztę, żeby nie grzać płytki ESP.",
        "ESP32 wpinasz anteną do górnej krawędzi; niebieski pad to pin 3V3 płytki ESP32.",
    ]),
    dict(kind="test", stage="3. Uruchomienie", title="Pomiar i pierwsze uruchomienie", refs=["A1", "JP1", "J1"], nets=MAIN_POWER, body=[
        "Bez ESP32: rezystancja +5VSB–GND i ESP_3V3–GND bez zwarcia.",
        "Wepnij ESP32 anteną do górnej krawędzi. <b>Zdejmij zworkę JP1 przed podłączeniem USB</b>: to jedyna izolacja między USB a +5VSB z ATX. Po USB ESP32 powinien wystartować i dać się zaprogramować.",
        "Praca z ATX: USB odłączone, JP1 założona. Nigdy nie podłączaj zasilania do pinu 3V3 płytki ESP32.",
    ]),
],
"panel": [
    dict(kind="info", stage="Przed startem", title="Przygotuj stanowisko i sprawdź gołą płytkę", refs=["C2", "J1"], nets=PANEL_POWER, body=[
        "Narzędzia i temperatura jak przy modułach. Panel bierze +3V3 z płyty głównej przez taśmę J1.",
        "Na gołej płytce zmierz rezystancję +3V3–GND (pola C2). Ma nie być zwarcia.",
    ]),
    dict(kind="part", stage="1. SMD", title="Ekspander MCP23017", refs=["U1"], pin1=True, body=[
        "Szeroka SOIC-28. <b>Pin 1 (kropka lub wcięcie) na niebieski pad.</b> Najpierw dwa narożne piny, kontrola pod lupą, potem reszta; mostki zdejmij plecionką z topnikiem.",
    ]),
    dict(kind="part", stage="1. SMD", title="Kondensatory i rezystory", refs=["C1", "C2", "R1", "R2", "R3"], body=[
        "C1 = 100 nF, C2 = 10 µF (bez nadruku). R1/R2 = 330 Ω (napis 331, diody ATX ON i ESP), R3 = 10 kΩ (napis 103, RESET ekspandera).",
    ]),
    dict(kind="test", stage="1. SMD", title="Pomiar po SMD", refs=["C2", "U1"], nets=PANEL_POWER, body=[
        "Lupa: mostki między nóżkami U1. Rezystancja +3V3–GND bez zwarcia.",
    ]),
    dict(kind="part", stage="2. Złącza", title="Gniazdo wyświetlacza OLED", refs=["J4"], pin1=True, body=[
        "Gniazdo żeńskie 1 × 4: GND, VCC, SCL, SDA (pin 1 = GND na niebieskim padzie). Lutuj prosto, prostopadle do płytki.",
        "<b>Niektóre moduły SSD1306 mają zamienione GND i VCC:</b> przed wpięciem wyświetlacza porównaj napisy na jego pinach z tą kolejnością.",
    ]),
    dict(kind="part", stage="2. Złącza", title="Złącze kabla do płyty głównej", refs=["J1"], pin1=True, body=[
        "IDC 2 × 5 z obudową. <b>Klucz jak na nadruku</b>, trójkąt na obudowie na kwadratowy pad.",
    ]),
    dict(kind="part", stage="2. Złącza", title="Złącza rozszerzeń", refs=["J2", "J3"], pin1=True, body=[
        "J2 = JST-XH 6 pin (zapasowe wejścia ekspandera), J3 = JST-XH 4 pin (I2C). Ścianka z wypustkami jak na nadruku.",
    ]),
    dict(kind="part", stage="3. Przyciski i diody", title="Przyciski", refs=["SW1", "SW2", "SW3", "SW4", "SW5"], body=[
        "Przyciski 6 mm: POWER, PREV, PLAY, STOP, NEXT. Wciśnij do oporu, żeby leżały płasko, i przylutuj cztery nóżki.",
    ]),
    dict(kind="part", stage="3. Przyciski i diody", title="Diody LED 3 mm", refs=["D1", "D2", "D3", "D4"], pin1=True, led="tht", mark="katoda", body=[
        "D1 STANDBY, D2 RAILS, D3 ATX ON, D4 ESP. Diody o Vf około 2 V (czerwone, zielone, żółte).",
        "<b>Katoda (krótsza nóżka, ścięta krawędź obudowy) na niebieski pad.</b>",
        "Wysokość ustaw pod przednią ścianę obudowy: przylutuj jedną nóżkę, wyrównaj diodę, potem drugą.",
    ]),
    dict(kind="test", stage="4. Kontrola", title="Kontrola końcowa", refs=["J1", "J4", "C2"], nets=PANEL_POWER, body=[
        "Umyj topnik, obejrzyj płytkę pod lupą. Rezystancja +3V3–GND bez zwarcia.",
        "Połącz panel z J6 płyty głównej taśmą 2 × 5. Przy obecnym +5VSB świeci STANDBY, przy włączonym ATX świeci RAILS. Te dwie diody działają bez firmware.",
    ]),
]}


def mm(v):
    return round(pcbnew.ToMM(v), 3)


def package(fpid):
    return next((name for frag, name in PACKAGES if frag in fpid), fpid.split(":")[-1])


def resistor_code(value):
    """Three-digit SMD resistor code: 10k -> 103, 33 -> 330, 4.7k -> 472."""
    m = re.fullmatch(r"([\d.]+)([kM]?)", value)
    if not m:
        return ""
    ohms = round(float(m.group(1)) * {"": 1, "k": 1e3, "M": 1e6}[m.group(2)])
    digits = str(ohms)
    return digits[:2] + str(len(digits) - 2) if ohms >= 10 else ""


def marking(value, fpid):
    for (val, frag), text in MARKINGS.items():
        if val in (value, "*") and frag in fpid:
            return text
    if ":R_" in fpid:
        return resistor_code(value)
    return ""


def side(dx, dy):
    """Where pad 1 sits relative to the part centre, as seen on the drawing."""
    parts = []
    if dy < -0.3: parts.append("u góry")
    if dy > 0.3: parts.append("na dole")
    if dx < -0.3: parts.append("po lewej")
    if dx > 0.3: parts.append("po prawej")
    return ", ".join(parts)


def silkscreen_svg(pcb_path):
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / "silk.svg"
        subprocess.run([KICAD_CLI, "pcb", "export", "svg", "--mode-single", "-l", "F.Silkscreen",
                        "--page-size-mode", "2", "--exclude-drawing-sheet", "-o", str(out), str(pcb_path)],
                       check=True, capture_output=True)
        text = out.read_text()
    body = text[text.index("<g "):text.rindex("</svg>")]
    body = re.sub(r"<text[^>]*>.*?</text>", "", body, flags=re.S)
    body = re.sub(r"<desc>.*?</desc>", "", body)
    body = re.sub(r"(\d+\.\d\d)\d+", r"\1", body)
    return re.sub(r"#[0-9A-Fa-f]{6}", "#f4f4ee", body)


def board_data(pcb_path):
    board = pcbnew.LoadBoard(str(pcb_path))
    edge = board.GetBoardEdgesBoundingBox()
    # kicad-cli "board area only" plots start at the centre of the 0.1 mm edge line,
    # while the bounding box includes the line width.
    ox, oy = mm(edge.GetX()) + 0.05, mm(edge.GetY()) + 0.05
    width, height = pcbnew.ToMM(edge.GetWidth()) - 0.1, pcbnew.ToMM(edge.GetHeight()) - 0.1

    def pt(p):
        return round(pcbnew.ToMM(p.x) - ox, 3), round(pcbnew.ToMM(p.y) - oy, 3)

    tracks, vias = [], []
    for t in board.GetTracks():
        cls = t.GetClass()
        if cls == "PCB_TRACK" and t.GetLayer() == pcbnew.F_Cu:
            (x1, y1), (x2, y2) = pt(t.GetStart()), pt(t.GetEnd())
            tracks.append(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke-width="{mm(t.GetWidth())}"/>')
        elif cls == "PCB_VIA":
            x, y = pt(t.GetPosition())
            vias.append(f'<circle cx="{x}" cy="{y}" r="{mm(t.GetWidth(pcbnew.F_Cu)) / 2}"/>')

    parts = {}
    for f in board.GetFootprints():
        ref = f.GetReference()
        if f.IsFlipped() or not f.Pads():
            continue
        pads, holes = [], []
        for p in f.Pads():
            if p.GetDrillSize().x:
                x, y = pt(p.GetPosition())
                holes.append([x, y, mm(p.GetDrillSize().x) / 2])
            if p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH:
                continue
            outline = p.GetEffectivePolygon(pcbnew.F_Cu, pcbnew.ERROR_INSIDE).Outline(0)
            d = "M" + "L".join("%g %g" % pt(outline.CPoint(i)) for i in range(outline.PointCount())) + "Z"
            pads.append(dict(n=p.GetNumber(), net=p.GetNetname(), d=d))
        crt = f.GetCourtyard(pcbnew.F_CrtYd).BBox()
        if crt.GetWidth() == 0:
            crt = f.GetBoundingBox(False)
        x0, y0 = pt(crt.GetPosition())
        cx, cy = pt(f.GetPosition())
        fpid = f.GetFPIDAsString()
        pin1 = next((p for p in f.Pads() if p.GetNumber() == "1"), None)
        p1xy = list(pt(pin1.GetPosition())) if pin1 else None
        where = side(p1xy[0] - cx, p1xy[1] - cy) if pin1 else ""
        parts[ref] = dict(v=f.GetValue(), pkg=package(fpid), mark=marking(f.GetValue(), fpid),
                          box=[x0, y0, mm(crt.GetWidth()), mm(crt.GetHeight())],
                          pads=pads, holes=holes, p1=where, p1xy=p1xy)
    return dict(w=round(width, 2), h=round(height, 2), parts=parts,
                tracks="".join(tracks), vias="".join(vias))


def main():
    key = sys.argv[1] if len(sys.argv) > 1 else "fdd"
    folder, title = BOARDS[key]
    pcb_path = HARDWARE / folder / f"surrklank-{folder}.kicad_pcb"
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else (
        HARDWARE / "fabrication" / "assembly" / f"surrklank-{folder}-assembly.html")
    data = board_data(pcb_path)
    steps = STEPS[key]
    missing = sorted({r for s in steps for r in s["refs"]} - set(data["parts"]))
    soldered = {r for s in steps if s["kind"] == "part" for r in s["refs"]}
    skipped = sorted(r for r, p in data["parts"].items() if p["pads"] and r not in soldered)
    if missing:
        sys.exit(f"steps name parts not on the board: {missing}")
    if skipped:
        sys.exit(f"parts with pads that no step solders: {skipped}")
    page = (Path(__file__).with_name("assembly_template.html").read_text()
            .replace("__TITLE__", html.escape(title))
            .replace("__KEY__", key)
            .replace("__SILK__", silkscreen_svg(pcb_path))
            .replace("__TRACKS__", data.pop("tracks"))
            .replace("__VIAS__", data.pop("vias"))
            .replace("__DATA__", json.dumps(dict(board=data, steps=steps), ensure_ascii=False)
                     .replace("</", "<\\/")))
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(page)
    print(out)


if __name__ == "__main__":
    main()
