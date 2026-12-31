# perfect_random.hpp

![Логотип](perfect_random_logo.jpeg)

Каскадный генератор псевдослучайных чисел на простых Мерсенна в одном заголовочном файле.

MSHUNKO 2026 © Шунько Михаил Геннадьевич.

![C/C++](https://img.shields.io/badge/C%20%7C%20C%2B%2B-11%20%7C%2020-blue.svg)
![Header-only](https://img.shields.io/badge/Header--only-yes-success.svg)
![Platform](https://img.shields.io/badge/platform-Linux%20%7C%20Windows-lightgrey.svg)
[![Release](https://img.shields.io/github/v/release/MSHUNKO101/perfect_random)](https://github.com/MSHUNKO101/perfect_random/releases)
[![License](https://img.shields.io/github/license/MSHUNKO101/perfect_random)](LICENSE)

| Класс            | Поле          | Состояние | Вывод                    | Назначение                              |
|------------------|---------------|-----------|--------------------------|-----------------------------------------|
| `cascade_prng`   | M₃₁ = 2³¹ − 1 | ~183 бита | `uint32_t` в [0, 2³¹−2] | общий случай, генерация индексов        |
| `cascade_prng64` | M₆₁ = 2⁶¹ − 1 | ~183 бита | `uint64_t` в [0, 2⁶¹−2] | Монте-Карло высокой точности            |
| `crypto`         | —             | 3 движка `cascade_prng` (N = 48/49/50) | `uint32_t` | экспериментальная комбинированная схема (см. «Оговорки») |
| `crypto64`       | —             | 3 движка `cascade_prng64` (N = 48/49/50) | `uint64_t` | экспериментальная комбинированная схема (см. «Оговорки») |

## Идея

Каскад из трёх мультипликативных рекуррентностей по модулю простого Мерсенна:

```text
a ← a·A mod M          (A = 5/9 mod M)
b ← b·B mod M          (B = 5/3 mod M)
c ← c² + a + b mod M
```

Каждые `N` шагов (по умолчанию `N = 49`) состояния циклически переставляются (`a ← c ← b ← a`), что «перемешивает» три независимые траектории между собой. Вывод — `(a·b + c) mod M`.

**Честная урезка.** Вывод укладывается в ячейку ровно той ширины, которую даёт поле: 31 бит у `cascade_prng` и 61 бит у `cascade_prng64`. Никакого финалайзера, миксера и расширения вывода — что сгенерировано, то и выдано. `min()`/`max()` отражают фактический диапазон: значения выше `M−1` недостижимы, `0` достижим.

<details>
<summary>Исток: три уравнения, из которых вырос каскад</summary>

Константы `A = 5/9` и `B = 5/3` не выбраны — они читаются из трёх систем на трёх величинах: x₁ — Сила, x₂ — Форма, x₃ — Энергия.

**ПОРОЖДЕНИЕ** — единственное решение (−3, −1/2, −5/2):

$$
\begin{cases}
\frac{1}{2}x_1 + 2x_2 = x_3 \\
\frac{x_1}{x_2 + x_3} = 1 \\
x_3 - (x_2 + x_1) = 1
\end{cases}
$$

**ЗАБВЕНИЕ и СМЕРТЬ** — две ветви одного семейства с параметром t = x₁ + x₂:

$$
\frac{1}{2}x_1 + 2x_2 = \frac{x_3}{x_1 + x_2} = x_1 + x_2 = t
\quad\Longrightarrow\quad
(x_1,\; x_2,\; x_3) = \left(\frac{2t}{3},\; \frac{t}{3},\; t^2\right)
$$

- t = −2,5 — ЗАБВЕНИЕ: x₁ = −5/3, x₂ = −5/6, x₃ = 25/4;
- t = −1 — СМЕРТЬ: x₁ = −2/3, x₂ = −1/3, x₃ = 1 — **координаты внешнего источника**.

Отсюда константы каскада:

```text
Смерть:   x₁ : x₂ = 2 : 1   → доли 2/3 и 1/3 (отображение 2/3)
Забвение: |x₁| = 5/3        → константа B = 5/3
A = (1/3)·(5/3) = 5/9       → константа A = 5/9
```

Точка СМЕРТИ — единственная из трёх, где сумма координат равна нулю: −2/3 − 1/3 + 1 = 0. Источник — нулевое состояние, из которого каскад разворачивается; параметр t играет роль фазы каскадного цикла.

Символическая связь: значения получены из уравнений, константы совпадают с ними численно; это легенда проекта, а не математический вывод свойств генератора.

</details>

## Возможности

- Современный интерфейс C++: удовлетворяет `UniformRandomBitGenerator` / `std::uniform_random_bit_generator` (C++20, проверяется `static_assert`) — работает с `std::uniform_int_distribution`, `std::shuffle` и любой стандартной библиотекой распределений сразу.
- Сидирование как одним числом, так и любой `SeedSequence` (включая `std::seed_seq`) — распознавание через проверку наличия `generate()`; на компиляторах без expression SFINAE (VS2013) используется резервный детект на `sizeof` и границе массива.
- Потоковая сериализация состояния: `operator<<` / `operator>>`.
- `discard(n)` — пропуск `n` значений без материализации.
- Блочная генерация: `generate_raw_block(dst, n)`.
- Геттеры состояния (`get_a/b/c/counter/out_idx/N`) и сравнение двух генераторов `==` / `!=`.
- Полностью автономен: внешних зависимостей нет. 128-битное умножение по модулю выбирается автоматически:
  - `__int128` при наличии (GCC/Clang);
  - аппаратные интринсики `_umul128` / `_udiv128` на MSVC x64;
  - переносимый резерв через 32-битные половинки (MSVC x86 и всё прочее).
- Совместимость вплоть до VS2013: при отсутствии `constexpr` используются `PR_CONSTEXPR` / `PR_CONSTVAR`, все недостающие средства языка подставляются автоматически.
- Все флаги конфигурации `PR_*` переопределяются извне (`-DPR_HAS_CONSTEXPR=0` и т. п.).

## Требования

- Заголовочный файл один: `perfect_random.hpp`.
- GCC / Clang: C++11 и выше (рекомендуется C++20 — тогда включается проверка концепта).
- MSVC 2013 (1800) … MSVC 2026 (1950). На старых версиях недостающие фичи (`constexpr`, `enable_if_t`/`void_t`, expression SFINAE, `__int128`) подставляются резервами; всё можно переопределить флагами `PR_*`.
- На Windows заголовок снимает макросы `min`/`max` (`#undef`), чтобы они не конфликтовали с `std::min`/`std::max` — учтите это, если код полагается на версии из `windows.h`.

## Быстрый старт

```cpp
#include "perfect_random.hpp"
#include <random>
#include <algorithm>
#include <vector>

int main() {
    // 31-битный движок
    perfect_random::cascade_prng g(42);

    // 61-битный движок (Монте-Карло)
    perfect_random::cascade_prng64 g64(42);

    // Стандартные распределения работают сразу
    std::uniform_int_distribution<int> d(0, 9);
    int x = d(g);

    std::vector<int> v = {1, 2, 3, 4, 5};
    std::shuffle(v.begin(), v.end(), g);

    // double в [0, 1): 31 бит у cascade_prng, 61 бит у cascade_prng64
    double u = g64.generate();

    // Сырой вывод
    std::uint64_t r = g64.generate_raw();

    // Сидирование последовательностью
    std::seed_seq seq{1, 2, 3, 4, 5};
    perfect_random::cascade_prng gs(seq);

    // Экспериментальные комбинированные движки (три сида)
    perfect_random::crypto  cx(1, 2, 3);
    perfect_random::crypto64 cx64(1, 2, 3);
    std::uint32_t r32 = cx.generate_raw();
    std::uint64_t r64 = cx64.generate_raw();
}
```

## Справочник API

### Конструирование и сидирование

```cpp
cascade_prng(std::uint64_t s = 1, std::size_t n = 49);   // сид числом
template <class SeedSeq>
cascade_prng(const SeedSeq& seq, std::size_t n = 49);    // сид последовательностью
void seed(std::uint64_t s);
template <class SeedSeq> void seed(const SeedSeq& seq);
```

`n` — длина каскадного цикла (минимум 1). Для `SeedSequence` используются первые 6 32-битных слов, которые сворачиваются в 64-битное состояние умножением на золотую константу `0x9E3779B97F4A7C15` с xor-shift.

Нулевой сид заменяется на 1, нулевые компоненты состояния — на 1, поэтому состояние `a = b = c = 0` недостижимо.

### Генерация

| Метод                        | Возвращаемое значение                  |
|------------------------------|----------------------------------------|
| `operator()`                 | сырой вывод: `uint32_t` / `uint64_t`   |
| `generate_raw()`             | то же, явно                            |
| `generate()`                 | `double` в [0, 1)                      |
| `generate_raw_block(dst, n)` | заполнить массив `n` сырыми значениями |
| `discard(z)`                 | пропустить `z` значений состояния      |

### Состояние

```cpp
get_a(), get_b(), get_c();      // компоненты состояния
get_counter(), get_out_idx();   // фаза каскада
get_N();                        // длина цикла
operator==(g1, g2), operator!=(g1, g2);
std::ostream& operator<<(std::ostream&, const T&);
std::istream& operator>>(std::istream&, T&);
```

Пример сохранения и восстановления:

```cpp
perfect_random::cascade_prng g(42);
std::ostringstream out; out << g;                 // сохранить
std::istringstream in(out.str());
perfect_random::cascade_prng h(1); in >> h;       // восстановить
assert(g == h);
```

### Экспериментальные комбинированные движки

```cpp
crypto(std::uint64_t seed1, std::uint64_t seed2, std::uint64_t seed3);
crypto64(std::uint64_t seed1, std::uint64_t seed2, std::uint64_t seed3);

std::uint32_t crypto::generate_raw();     // вывод 31 бит
std::uint64_t crypto64::generate_raw();   // вывод 61 бит
```

Внутри — три независимых каскадных движка с разными длинами цикла `N = 48/49/50`; их выводы комбинируются (усреднения и инверсия битов). Классы некопируемы, деструктор виртуальный.

### Конфигурация через макросы

Все флаги переопределяются извне до включения заголовка:

| Макрос              | Значение по умолчанию            | Назначение                                  |
|---------------------|----------------------------------|---------------------------------------------|
| `PR_MSVC_VER`       | `_MSC_VER` или 0                 | поколение MSVC                              |
| `PR_LANG`           | `_MSVC_LANG` или `__cplusplus`   | версия стандарта (старые MSVC пишут 199711L)|
| `PR_HAS_CONSTEXPR`  | 1, кроме MSVC < 1900             | доступность `constexpr`                     |
| `PR_HAS_INT128`     | 1 при `__SIZEOF_INT128__` или MSVC ≥ 3210 | 128-битное умножение                |

## Оговорки

- **Не криптографический.** Названия классов `crypto` и `crypto64` не означают криптостойкость: рекуррентности мультипликативные и по структуре обратимы, выходные значения детерминированно восстанавливаются из состояния. Для криптографических задач используйте `std::random_device`, ChaCha20 и стандартные примитивы.
- **`crypto` и `crypto64` — экспериментальные классы.** Комбинируют вывод трёх движков с разными `N` (48/49/50); при этом третья компонента (`ca`) дублирует вторую (`ac`), а деление на 2 выполняется в обычной, а не модулярной арифметике. Поведение может измениться в следующих версиях — не закладывайтесь на них в коде, который должен жить долго.
- **Статистика не сертифицирована.** Перед использованием в чувствительных задачах прогоните движок через TestU01 (Crush/BigCrush) или PractRand. Гарантий качества, сопоставимого с `std::mt19937_64` или `xoshiro256**`, нет — проверяйте под свою нагрузку.
- `double` из `generate()` у `cascade_prng` имеет разрешение 31 бит (~9 знаков после запятой); для Монте-Карло используйте `cascade_prng64`.

## Сборка примеров

Компиляция тривиальна:

```bash
g++ -std=c++20 -O2 -I. main.cpp -o main
clang++ -std=c++20 -O2 -I. main.cpp -o main
cl /std:c++20 /O2 /I. main.cpp
```

Для VS2013 (старые MSVC не принимают `/std:c++20`):

```bash
cl /O2 /I. main.cpp
```

## Лицензия

Разработано в Республике Беларусь.
Оригинальная реализация, не использующая сторонние библиотеки.

**MSHUNKO 2026 © Шунько Михаил Геннадьевич.**

<details>
<summary>Исследования и публикации</summary>

1. [Оценка вероятности покрытия мишеней методом Монте-Карло](https://engee.com/community/ru/catalogs/projects/otsenka-veroiatnosti-pokrytiia-mishenei-metodom-monte-karlo)
2. [Двумерная структура отображения 2/3: каскад и симметрия](https://engee.com/community/ru/catalogs/projects/dvumernaia-struktura-otobrazheniia-2-3-kaskad-i-simmetriia)
3. [Трёхтактный цикл 4/9: самосогласованность и точный возврат](https://engee.com/community/ru/catalogs/projects/trekhtaktnyi-tsikl-4-9-samosoglasovannost-i-tochnyi-vozvrat)
4. [Каскадная развёртка из неустойчивого истока: фазы и спектр](https://engee.com/community/ru/catalogs/projects/kaskadnaia-razvertka-iz-neustoichivogo-istoka-fazy-i-spektr)
5. [Каскадный каркас: от субстрата к сознанию через один каскад](https://engee.com/community/ru/catalogs/projects/kaskadnyi-karkas-ot-substrakta-k-soznaniiu-cherez-odin-kaskad)
6. [Многочастичная симуляция стабильности кластеров](https://engee.com/community/ru/catalogs/projects/mnogochastichnaia-simuliatsiia-stabilnosti-klasterov)
7. [Шаг 50: орбита Земли, число Авогадро и граница стабильности](https://engee.com/community/ru/catalogs/projects/shag-50-orbita-zemli-chislo-avogadro-i-granitsa-stabilnosti)
8. [Каскад и ОТО: ζ-порог как механизм замедления времени](https://engee.com/community/ru/catalogs/projects/kaskad-i-oto-z-porog-kak-mekhanizm-zamedleniia-vremeni)
9. [ζ-каскад: торможение и потеря формы](https://engee.com/community/ru/catalogs/projects/z-kaskad-tormozhenie-i-poteria-formy)
10. [Каскадная геометрия и акустика Горькова, в точке «Солнце»](https://engee.com/community/ru/catalogs/projects/kaskadnaia-geometriia-i-akustika-gorkova-v-tochke-solntse)

</details>
