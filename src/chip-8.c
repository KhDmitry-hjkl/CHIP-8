// Очень помогло: http://www.codeslinger.co.uk/pages/projects/chip8.html
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <raylib.h>
#include <math.h>
#include <time.h>
#define ERROR_INVALID_PC_FORMAT_STRING "The program counter (= %d) refers to a non-existent address.\n"\
                                        "The interpreter has been paused "\
                                        "(it is assumed that continuing execution will result in a segmentation fault).\n"
#define ERROR_INVALID_OPCODE_FORMAT_STRING "Invalid instruction: %x. Founded at: %d byte.\nThe interpreter has been paused.\n"
#define AUDIO_BUFFER_SIZE (4096)
#define AUDIO_SAMPLE_RATE (44100)
#define AUDIO_FREQUENCY   (100)
#define CHIP8_WIDTH       (64)
#define CHIP8_HEIGHT      (32)
#define WINDOW_WIDTH      (640)
#define WINDOW_HEIGHT     (320)
#define SCALE             (10)
#define FPS               (60)

// TODO: Общий рефакторинг

typedef unsigned char  byte;
typedef unsigned short word;

byte chip8_ram[0x1000]= { }; // Хватит всем
byte chip8_regs[16]   = { }; // CHIP-8 имеет 15 регистров общего назначения. reg[0xF] является флагом переноса
byte chip8_screen[CHIP8_WIDTH][CHIP8_WIDTH] = { }; // CHIP-8 использует дисплей с разршением 64 на 32
word chip8_stack[256] = { }; // Используется лишь для хранения адресов, какого-либо заданного лимита нет (но RCA 1802 выделял всего 48 бит!)
byte chip8_sp          = 0;  // Stack pointer
word chip8_pc          = 0;  // Program counter
word chip8_ptr_reg     = 0;  // Специальный 12-битовый регистр для хранения адресов
byte chip8_delay_timer = 0;  // Декрементируется до нуля с частотой 60Гц
byte chip8_sound_timer = 0;  // Декрементируется до нуля с частотой 60Гц. Пока не равен нулю, должен проигрываться звук
const byte chip8_fontset[16][5] = {   // <-- Нашёл на гитхабе у piguycs/chip8. Стандратный шрифт
    { 0xF0, 0x90, 0x90, 0x90, 0xF0 }, // 0
    { 0x20, 0x60, 0x20, 0x20, 0x70 }, // 1
    { 0xF0, 0x10, 0xF0, 0x80, 0xF0 }, // 2
    { 0xF0, 0x10, 0xF0, 0x10, 0xF0 }, // 3
    { 0x90, 0x90, 0xF0, 0x10, 0x10 }, // 4
    { 0xF0, 0x80, 0xF0, 0x10, 0xF0 }, // 5
    { 0xF0, 0x80, 0xF0, 0x90, 0xF0 }, // 6
    { 0xF0, 0x10, 0x20, 0x40, 0x40 }, // 7
    { 0xF0, 0x90, 0xF0, 0x90, 0xF0 }, // 8
    { 0xF0, 0x90, 0xF0, 0x10, 0xF0 }, // 9
    { 0xF0, 0x90, 0xF0, 0x90, 0x90 }, // A
    { 0xE0, 0x90, 0xE0, 0x90, 0xE0 }, // B
    { 0xF0, 0x80, 0x80, 0x80, 0xF0 }, // C
    { 0xE0, 0x90, 0x90, 0x90, 0xE0 }, // D
    { 0xF0, 0x80, 0xF0, 0x80, 0xF0 }, // E
    { 0xF0, 0x80, 0xF0, 0x80, 0x80 }  // F
};

// `CHIP-8     -->     QWERTY`
// `1  2  3  C  |  1  2  3  4`
// `4  5  6  D  |  Q  W  E  R`
// `7  8  9  E  |  A  S  D  F`
// `A  0  B  F  |  Z  X  C  V`
const byte keymap[16] = {KEY_X,    KEY_ONE, KEY_TWO, KEY_THREE, KEY_Q, KEY_W,
                         KEY_E,    KEY_A,   KEY_S,   KEY_D,     KEY_Z, KEY_C,
                         KEY_FOUR, KEY_R,   KEY_F,   KEY_V};

// Декрементирует `chip8_delay_timer` и `chip8_sound_timer`,
// если с прошлого вызова прошло более 1/60 секунды.
void update_timer() {

    static double prev = 0;
    double current = GetTime(); // Ну наверняка же таймеры делают не так!

    if (current > 1/60. + prev) {
        prev = current;
        if (chip8_delay_timer) chip8_delay_timer--;
        if (chip8_sound_timer) chip8_sound_timer--;
    }
}

// Издаёт заданный звук, если `chip8_sound_timer` больше нуля.
void play_sound_if_should(AudioStream stream) {

    if (chip8_sound_timer)
        ResumeAudioStream(stream);
    else
        PauseAudioStream(stream);
}

// Проигрыавемый звук. Передаётся в `PlayAudioStreamCallback`.
void wave(void *buf, unsigned samples) {
    // По-хорошему нужно просто создать отдельный массив и buf = arr;
    for (unsigned t = 0; t != samples; t++) // <-- меандр (квадратная волна sgn(sin(...)))
        ((float *)buf)[t] = sinf(2*PI*t/AUDIO_FREQUENCY) >= 0;
}

// Вызывает `DrawRectangle(SCALE*x, SCALE*y, SCALE, SCALE, chip8_screen[x][y]? WHITE : BLACK)` для каждого пикселя.
void draw_screen() {
    for (byte x = 0; x != CHIP8_WIDTH;  x++)
        for (byte y = 0; y != CHIP8_HEIGHT; y++)
            DrawRectangle(SCALE*x, SCALE*y, SCALE, SCALE, chip8_screen[x][y]? WHITE : BLACK);
    EndDrawing();
}

// Обнуляет регистры и таймеры, задёт сид генератора случайных чисел, записывает шрифт и сам файл в память.
void chip8_init(FILE *file) {

    /* (из википедии)
    * Язык CHIP-8 позволяет адресовать до 4096 байт памяти в адресном
    * пространстве от `0_16` до `FFF_16` с ячейками по 8 бит в формате
    * Big-Endian. При этом первые 512 байт памяти (с `0_16` до `1FF_16`)
    * зарезервированы интерпретатором CHIP-8 для программы интерпретатора и
    * хранения спрайтов, поэтому использование этого диапазона ячеек памяти
    * пользовательскими программами нежелательны. Пользовательские программы
    * могут быть загружены в любой участок памяти, но наиболее распространённым
    * вариантом является расположение программы с `200_16` по `FFF_16` адрес.
    */
    // "In modern CHIP-8 implementations, where the interpreter is running
    // natively outside the 4K memory space, there is no need to avoid the
    // lower 512 bytes of memory (0x000-0x1FF), and it is common to store font
    // data there."

    srand(time(NULL));

    chip8_ptr_reg = 0;
    chip8_pc      = 0x200;
    chip8_delay_timer = 0;
    chip8_sound_timer = 0;

    memset(chip8_regs, 0, sizeof(chip8_regs));
    memcpy(chip8_ram, chip8_fontset, sizeof(chip8_fontset));

    fseek(file, 0, SEEK_END);
    size_t file_size = ftell(file);
    rewind(file);
    fread(&chip8_ram[chip8_pc], sizeof(byte), file_size, file);
}

// Функция инкрементирует `chip8_pc` на `2` (размер опкода) и возвращает прочитанный опкод.
word read_word() {

    word res = chip8_ram[chip8_pc++];
    res <<= 8;
    res |= chip8_ram[chip8_pc++];

    return res;
}

/* ----------------------------------------------------------------------------- ОПКОДЫ
 * NNN: адрес
 * NN: 8-битовая константа
 * N: 4-битовая константа
 * X и Y: 4-битовые константы, ассоциируемые с регистрами (chip8_regs)
 * reg[N]: Один из 16 доступных регистров. N может принимать значения от `0x0` до `0xF`
 * chip8_pc: Программный счётчик
 * chip8_ptr_reg: 12-битовый регистр для хранения адресов
 */
// В CHIP-8 все опкоды занимают по 2 байта.
// На википедии есть табличка, но, если верить chip8-test-suite, она немного
// расходится с оригинальной спецификацией.
// См. https://en.wikipedia.org/wiki/CHIP-8

// Calls machine code routine... ?
void opcode0NNN(word opcode) { (void)opcode; }

// goto NNN
// `pc = NNN`
void opcode1NNN(word opcode) {
    chip8_pc = opcode & 0x0FFF;
}

// Очистка экрана (массива `chip8_screen`).
void opcode00E0(word opcode) {
    (void)opcode;
    memset(chip8_screen, 0, sizeof(chip8_screen));
}

// Возврат из процедуры.
// `(pc = stack[--sp])`
void opcode00EE(word opcode) {
    (void)opcode;
    chip8_pc = chip8_stack[--chip8_sp];
}

// Вызов процедуры.
// `(stack[sp++] = pc; pc = NNN)`
void opcode2NNN(word opcode) {
    chip8_stack[chip8_sp++] = chip8_pc;
    chip8_pc = opcode & 0x0FFF;
}

// Пропускает следующую инструкцию, если `reg[X] == NN`.
// `(if (reg[X] == NN) pc += 2)`
void opcode3XNN(word opcode) {
    byte x = chip8_regs[(opcode & 0x0F00) >> 8];
    byte NN = (opcode & 0x00FF);
    if (x == NN)
        chip8_pc += 2;
}

// Пропускает следующую инструкцию, если `reg[X] != NN`.
// `(if (reg[X] != NN) pc += 2)`
void opcode4XNN(word opcode) {
    byte x = chip8_regs[(opcode & 0x0F00) >> 8];
    byte NN = (opcode & 0x00FF);
    if (x != NN)
        chip8_pc += 2;
}

// Пропускает следующую инструкцию, если `reg[X] == reg[Y]`.
// `(if (reg[X] == reg[Y]) pc += 2)`
void opcode5XY0(word opcode) {
    byte x = chip8_regs[(opcode & 0x0F00) >> 8];
    byte y = chip8_regs[(opcode & 0x00F0) >> 4];
    if (x == y)
        chip8_pc += 2;
}

// `reg[X] = NN`
void opcode6XNN(word opcode) {
    chip8_regs[(opcode & 0x0F00) >> 8] = opcode & 0x00FF;
}

// `reg[X] += NN`
void opcode7XNN(word opcode) {
    chip8_regs[(opcode & 0x0F00) >> 8] += opcode & 0x00FF;
}

// `reg[X] = reg[Y]`
void opcode8XY0(word opcode) {
    chip8_regs[(opcode & 0x0F00) >> 8] = chip8_regs[(opcode & 0x00F0) >> 4];
}

// `reg[X]  |= reg[Y];`
// `reg[0xF] = 0;`
void opcode8XY1(word opcode) {
    chip8_regs[(opcode & 0x0F00) >> 8] |= chip8_regs[(opcode & 0x00F0) >> 4];
    chip8_regs[0xF] = 0;
}

// `reg[X]  &= reg[Y];`
// `reg[0xF] = 0;`
void opcode8XY2(word opcode) {
    chip8_regs[(opcode & 0x0F00) >> 8] &= chip8_regs[(opcode & 0x00F0) >> 4];
    chip8_regs[0xF] = 0;
}

// `reg[X]  ^= reg[Y];`
// `reg[0xF] = 0;`
void opcode8XY3(word opcode) {
    chip8_regs[(opcode & 0x0F00) >> 8] ^= chip8_regs[(opcode & 0x00F0) >> 4];
    chip8_regs[0xF] = 0;
}

// `reg[X]  += reg[Y];`
// `reg[0xF] = overflow? 1 : 0;`
void opcode8XY4(word opcode) {

    short val = chip8_regs[(opcode & 0x0F00) >> 8] + chip8_regs[(opcode & 0x00F0) >> 4];
    chip8_regs[(opcode & 0x0F00) >> 8] = val;
    chip8_regs[0xF] = val > 255;
}

// `reg[X]  -= reg[Y];`
// `reg[0xF] = overflow? 0 : 1;`
void opcode8XY5(word opcode) {

    byte x = (opcode & 0x0F00) >> 8;
    byte y = (opcode & 0x00F0) >> 4;
    byte overflow = !(chip8_regs[y] > chip8_regs[x]);

    chip8_regs[x]  -= chip8_regs[y];
    chip8_regs[0xF] = overflow;
}

// `reg[Y] = reg[X] >> 1`.
// А также сохраняет вытеснутый бит в `reg[0xF]`
void opcode8XY6(word opcode) { // Y?

    byte x = (opcode & 0x0F00) >> 8;
    byte y = (opcode & 0x00F0) >> 4;
    byte bit = chip8_regs[y] & 0x01;

    chip8_regs[x] = chip8_regs[y] >> 1;
    chip8_regs[0xF] = bit;
}

// `reg[X] = reg[Y] - reg[X];`
// `reg[0xF] = overflow? 0 : 1;`
void opcode8XY7(word opcode) {

    byte x = (opcode & 0x0F00) >> 8;
    byte y = (opcode & 0x00F0) >> 4;
    byte overflow = !(chip8_regs[x] > chip8_regs[y]);

    chip8_regs[x]   = chip8_regs[y] - chip8_regs[x];
    chip8_regs[0xF] = overflow;
}

// `(reg[X] = reg[Y] << 1)`.
// А также сохраняет вытеснутый бит в `reg[0xF]`
void opcode8XYE(word opcode) {

    byte x = (opcode & 0x0F00) >> 8;
    byte y = (opcode & 0x00F0) >> 4;
    byte bit = (chip8_regs[y] & 0x80) >> 7;

    chip8_regs[x] = chip8_regs[y] << 1;
    chip8_regs[0xF] = bit;
}

// Пропускает следующую инструкцию, если `reg[X] != reg[Y]`.
// `(if (reg[X] != reg[Y]) pc += 2)`
void opcode9XY0(word opcode) {

    byte x = chip8_regs[(opcode & 0x0F00) >> 8];
    byte y = chip8_regs[(opcode & 0x00F0) >> 4];
    if (x != y)
        chip8_pc += 2;
}

// `chip8_ptr_reg = NNN`
void opcodeANNN(word opcode) {
    chip8_ptr_reg = (opcode & 0x0FFF);
}

// goto NNN + reg[0]
// `pc = (NNN + reg[0])`
void opcodeBNNN(word opcode) {
    chip8_pc = (opcode & 0x0FFF) + chip8_regs[0];
}

// `reg[x] = (rand() % 255) & NN`
void opcodeCXNN(word opcode) {
    chip8_regs[(opcode & 0x0F00) >> 8] = (rand() % 255) & (opcode & 0x00FF);
}

// Рисует спрайт на координатах `(reg[X], reg[Y])` шириной `8` и высотой `N`.
// (из википедии)
// Для экранного вывода в языке CHIP-8 используется дисплей с разрешением `64` на
// `32` пикселя. Отрисовка на экране происходит спрайтами. Спрайт в CHIP-8
// представляет собой массив размером до 15 байт хранящийся в области памяти
// интерпретатора, где каждый бит с состоянием `0` или `1` обозначает черный и
// белый цвет пикселя в строке длиной `8` пикселя соответственно, при этом, при
// наложении двух спрайтов друг на друга накладывающиеся пиксели инвертируется.
// В этом случае `reg[0xF]` устанавливается равным `1`. Если наложения не
// произошло, `reg[0xF]` присвается `0`.
// Одновременно интерпретатор может хранить до `16` спрайтов.
// Более подробно: https://laurencescotford.net/2020/07/19/chip-8-on-the-cosmac-vip-drawing-sprites/
void opcodeDXYN(word opcode) {

    byte x0 = chip8_regs[(opcode & 0x0F00) >> 8];
    byte y0 = chip8_regs[(opcode & 0x00F0) >> 4];
    byte sprite_height = (opcode & 0x000F);

    chip8_regs[0xF] = 0;

    for (byte line = 0; line != sprite_height; line++) {
        for (byte pixel = 0, curr_bit = 1<<7; pixel != 8; pixel++, curr_bit>>=1) {

            if (chip8_ram[chip8_ptr_reg+line] & curr_bit) {

                byte x, y;
                if (y0 + line >= CHIP8_HEIGHT) {
                    y = (y0 + line) % CHIP8_HEIGHT;
                    x = (x0 + pixel >= CHIP8_WIDTH)? (x0 + pixel) % CHIP8_WIDTH : x0 + pixel;
                }
                else
                    y = y0 + line, x = x0 + pixel;

                if (chip8_screen[x][y])
                    chip8_regs[0xF] = 1;

                chip8_screen[x][y] ^= 1;
            }
        }
    }
    draw_screen();
}

// Пропускает следующую инструкцию, если сохранённая в `reg[X]` (в его младшем полубайте) клавиша, нажата.
// `(if (IsKeyDown(reg[X] & 0x0F)) pc += 2)`
void opcodeEX9E(word opcode) {

    byte chip8_key = chip8_regs[(opcode & 0x0F00) >> 8] & 0x0F;
    if (IsKeyDown(keymap[chip8_key]))
         chip8_pc += 2;
}

// Пропускает следующую инструкцию, если сохранённая в `reg[X]` (в его младшем полубайте) клавиша, НЕ нажата.
// `(if (IsKeyUp(reg[X] & 0x0F)) pc += 2)`
void opcodeEXA1(word opcode) {

    byte chip8_key = chip8_regs[(opcode & 0x0F00) >> 8] & 0x0F;
    if (IsKeyUp(keymap[chip8_key]))
        chip8_pc += 2;
}

// `reg[X] = chip8_delay_timer`
void opcodeFX07(word opcode) {
    chip8_regs[(opcode & 0x0F00) >> 8] = chip8_delay_timer;
}

// ОЖИДАЕТ нажатия любой клавиши и записывает её в `reg[X]`. Во время ожидания таймеры продолжают убывать.
// `(reg[X] = get_key())`
void opcodeFX0A(word opcode) {

    for (byte i = 0; i != 16; i++) {
        if (IsKeyReleased(keymap[i])) { // Берёт первую попавшуюся!
            chip8_regs[(opcode & 0x0F00) >> 8] = i;
            return;
        }
    }
    chip8_pc -= 2;
}

// `chip8_delay_timer = reg[X]`
void opcodeFX15(word opcode) {
    chip8_delay_timer = chip8_regs[(opcode & 0x0F00) >> 8];
}

// `chip8_sound_timer = reg[X]`
void opcodeFX18(word opcode) {
    chip8_sound_timer = chip8_regs[(opcode & 0x0F00) >> 8];
}

// `chip8_ptr_reg += reg[X]`
void opcodeFX1E(word opcode) {
    chip8_ptr_reg += chip8_regs[(opcode & 0x0F00) >> 8];
}

// Задаёт значение `chip8_ptr_reg` в качестве адреса спрайта для символа из
// `reg[x]` (из его младшего полубайта). Символы представлены шрифтом 4x5.
// `(ptr_reg = sprite_addr[reg[X]])`
void opcodeFX29(word opcode) {
    chip8_ptr_reg = 5*chip8_regs[((opcode & 0x0F00) >> 8) & 0x0F]; // Шрифт загружается в chip8_ram[0]
}

// Записывает десятичное представление `reg[X]` в `chip8_rom[chip8_reg_address]`,
// при этом разряд сотен сохраняется по адресу `chip8_ptr_reg`,
// разряд десятков -- по адресу `chip8_ptr_reg+1`,
// а разряд единиц -- по адресу `chip8_ptr_reg+2`.
// `set_BCD(reg[X]) {`
// `rom[ptr_reg+0] = BCD(3);`
// `rom[ptr_reg+1] = BCD(2);`
// `rom[ptr_reg+2] = BCD(1);`
// `}`
void opcodeFX33(word opcode) {

    byte value = chip8_regs[(opcode & 0x0F00) >> 8];

    chip8_ram[chip8_ptr_reg]   = value / 100;
    chip8_ram[chip8_ptr_reg+1] = (value / 10) % 10;
    chip8_ram[chip8_ptr_reg+2] = value % 10;
}

// Сохраняет в памяти значения от `reg[0]` до `reg[X]` (включая `reg[X]`),
// начиная с адреса `chip8_ptr_reg`.
// `chip8_ptr_reg` увеличивается на 1 после каждого записанного значения.
// `(for (i=0..X) ram[ptr_reg++] = regs[i])`
void opcodeFX55(word opcode) {

    byte x = (opcode & 0x0F00) >> 8;
    for (byte i = 0; i <= x; i++)
         chip8_ram[chip8_ptr_reg++] = chip8_regs[i];
}

// Заполняет регистры от `reg[0]` до `reg[X]` (включая `reg[X]`) значениями из
// памяти, начиная с адреса `chip8_ptr_reg`.
// `chip8_ptr_reg` увеличивается на 1 после каждого прочитанного значения.
// `(for (i=0..X) regs[i] = ram[ptr_reg++])`
void opcodeFX65(word opcode) {

    byte x = (opcode & 0x0F00) >> 8;
    for (byte i = 0; i <= x; i++)
        chip8_regs[i] = chip8_ram[chip8_ptr_reg++];
}

// Выполняет переданный опкод.
byte exec_opcode(word opcode) {

    switch (opcode & 0xF000) {
        case 0xF000:
            switch (opcode & 0x00FF) {
                case 0x0007: opcodeFX07(opcode); break;
                case 0x000A: opcodeFX0A(opcode); break;
                case 0x0015: opcodeFX15(opcode); break;
                case 0x0018: opcodeFX18(opcode); break;
                case 0x001E: opcodeFX1E(opcode); break;
                case 0x0029: opcodeFX29(opcode); break;
                case 0x0033: opcodeFX33(opcode); break;
                case 0x0055: opcodeFX55(opcode); break;
                case 0x0065: opcodeFX65(opcode); break;
                default:     return 1;
            }
            break;
        case 0xE000:
            switch (opcode & 0x00FF) {
                case 0x00A1: opcodeEXA1(opcode); break;
                case 0x009E: opcodeEX9E(opcode); break;
                default: return 1;
            }
            break;
        case 0xD000: opcodeDXYN(opcode); break;
        case 0xC000: opcodeCXNN(opcode); break;
        case 0xB000: opcodeBNNN(opcode); break;
        case 0xA000: opcodeANNN(opcode); break;
        case 0x9000: opcode9XY0(opcode); break;
        case 0x8000:
            switch (opcode & 0x000F) {
                case 0x0000: opcode8XY0(opcode); break;
                case 0x0001: opcode8XY1(opcode); break;
                case 0x0002: opcode8XY2(opcode); break;
                case 0x0003: opcode8XY3(opcode); break;
                case 0x0004: opcode8XY4(opcode); break;
                case 0x0005: opcode8XY5(opcode); break;
                case 0x0006: opcode8XY6(opcode); break;
                case 0x0007: opcode8XY7(opcode); break;
                case 0x000E: opcode8XYE(opcode); break;
                default:     return 1;
            }
            break;
        case 0x7000: opcode7XNN(opcode); break;
        case 0x6000: opcode6XNN(opcode); break;
        case 0x5000: opcode5XY0(opcode); break;
        case 0x4000: opcode4XNN(opcode); break;
        case 0x3000: opcode3XNN(opcode); break;
        case 0x2000: opcode2NNN(opcode); break;
        case 0x1000: opcode1NNN(opcode); break;
        case 0x0000:
            switch (opcode & 0x000F) {
                case 0x0000: opcode00E0(opcode); break;
                case 0x000E: opcode00EE(opcode); break;
                default:     return 1;
            }
            break;
        default: {
            return 1;
        }
    }

    return 0;
}


int main(int argc, char* argv[]) {

    if (argc < 2) {
        puts("No input file.");
        exit(EXIT_FAILURE);
    }

    if (!(strcmp("--help", argv[1]) && strcmp("-h", argv[1]))) {
        puts("Usage: ./chip-8 /path/to/rom");
        exit(EXIT_SUCCESS);
    }

    FILE *file = fopen(argv[1], "r");
    if (file == NULL) {
        printf("Can't find \"%s\".", argv[1]);
        exit(EXIT_FAILURE);
    }


    InitWindow(WINDOW_WIDTH, WINDOW_HEIGHT, "CHIP-8");
    HideCursor(), SetTargetFPS(FPS);
    byte paused = 0;

    InitAudioDevice();
    SetAudioStreamBufferSizeDefault(AUDIO_BUFFER_SIZE);
    AudioStream stream = LoadAudioStream(AUDIO_SAMPLE_RATE, 16, 1);
    SetAudioStreamCallback(stream, wave);
    SetAudioStreamVolume(stream, .5);
    PlayAudioStream(stream);

    chip8_init(file);
    while (!WindowShouldClose()) {
        BeginDrawing();

        if (IsKeyPressed(KEY_SPACE)) {
            puts(paused? "Unpaused!" : "Paused!");
            paused = !paused;
        }
        if (!paused) {

            update_timer();
            play_sound_if_should(stream);

            if (chip8_pc >= sizeof(chip8_ram) || chip8_pc >= sizeof(chip8_ram) - 1) {
                paused = !paused;
                fprintf(stderr, ERROR_INVALID_PC_FORMAT_STRING, chip8_pc);
                continue;
            }

            if (exec_opcode(read_word())) {
                paused = !paused;
                chip8_pc -= 2;
                fprintf(stderr, ERROR_INVALID_OPCODE_FORMAT_STRING,
                        read_word(), 2*(chip8_pc-=2));
                continue;
            }
        }

        SwapScreenBuffer();
        PollInputEvents();
    }

    return 0;
}

