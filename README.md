

Простой эмулятор [CHIP-8](https://en.wikipedia.org/wiki/CHIP-8)
---
написанный из интереса.

Огромная благодарнось [этому гайду](http://www.codeslinger.co.uk/pages/projects/chip8/hardware.html)!
Эмулятор проходит все *необходимые* тесты [chip8-test-suite](https://github.com/Timendus/chip8-test-suite), но у него наверняка есть незамеченные проблемы.


Сборка
---
Через `cmake`:
```bash
$ cmake -B build && cmake --build build
```
Если у вас Windows, проверьте наличие `nmake` или укажите нужный генератор через ключ `-G`.

Программа использует [raylib](https://www.raylib.com/) и поставляется вместе с ней.


Использование
---
```bash
$ ./chip8 /path/to/rom
```
</br><br/>
Ввод переназначен таким образом:
```
CHIP-8     -->     QWERTY
1  2  3  C  |  1  2  3  4
4  5  6  D  |  Q  W  E  R
7  8  9  E  |  A  S  D  F
A  0  B  F  |  Z  X  C  V
```

Esc завершает работу, а пробел ставит выполнение на паузу.

