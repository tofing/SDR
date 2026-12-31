# SDR · Практика с ADALM-Pluto

**Вдовиченко Денис Валерьевич** · ИКС-431 · СибГУТИ

Осенний семестр 2026 года

## Практические работы

| Неделя | Работа | Материалы и результат |
| --- | --- | --- |
| 01 | [Архитектура ADALM-Pluto и GNU Radio](reports/01/README.md) | Схема приёмного тракта |
| 02 | [FM-приёмник и анализ спектра](reports/02/README.md) | Частоты дискретизации и спектр |
| 03 | [Приём I/Q через SoapySDR](reports/03/README.md) | Поток CS16 и график I/Q |
| 04 | [Буферы RX/TX и временные метки](reports/04/README.md) | Планирование передачи через 4 мс |
| 05 | [Обмен между двумя платами](reports/05/README.md) | Анализ записи I/Q |
| 06 | [Тестовый тон и форма импульса](reports/06/README.md) | Проверка буфера передатчика |
| 07 | [Формирование BPSK и QPSK](reports/07/README.md) | Сопоставление битов и символов |
| 08 | [Поиск кадра QPSK по коду Баркера](reports/08/README.md) | Проверка 16 символов |
| 09 | [Согласованная фильтрация](reports/09/README.md) | Модель канала BPSK |
| 10 | [Выбор фазы стробирования](reports/10/README.md) | Сравнение десяти фаз |
| 11 | [Символьная синхронизация Гарднера](reports/11/README.md) | Проверка захвата в модели |
| 12 | [Управление приёмником в ImGui](reports/12/README.md) | Разбор интерфейса и снимка |
| 13 | [Частотная синхронизация по преамбуле](reports/13/README.md) | Оценка сдвига на 300 кадрах |
| 14 | [Частотная коррекция после стробирования](reports/14/README.md) | Изменение фазы до и после коррекции |

## Запуск

Откройте [fm_rx.grc](gnuradio/fm_rx.grc) в GNU Radio Companion. Для приёма нужны блоки IIO, QT GUI и Audio. Перед запуском проверьте адрес ADALM-Pluto и выберите звуковой выход.

Для программ с радиомодулем нужны SoapySDR и модуль PlutoSDR. Пример сборки приёмника в Linux

~~~sh
g++ -std=c++17 src/radio/rx.cpp -o rx $(pkg-config --cflags --libs SoapySDR)
~~~

Проверка без платы

~~~sh
mkdir -p build
gcc -std=gnu11 tests/check_qpsk.c -o build/check_qpsk -lm
(cd build && ./check_qpsk)
g++ -std=c++17 src/receiver.cpp -o build/receiver
(cd build && ./receiver offline && ./receiver symbols)
python -m pip install -r requirements.txt
python scripts/plots.py --out build/plots
~~~

### Интерфейс приёмника

Для сборки в Linux нужны CMake, pkg-config, SoapySDR, SDL2 и OpenGL. Если в third_party нет ImGui и ImPlot, CMake загрузит их с GitHub.

~~~sh
cmake -S . -B build-gui -DBUILD_GUI=ON
cmake --build build-gui --target sdr_gui
./build-gui/sdr_gui
~~~

Кнопка «Симуляция» запускает модель канала. Кнопка «PCM» открывает запись I/Q в формате CS16.
