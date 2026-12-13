# Правила проекта

## Сборка и тесты

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release -j 6
ctest --test-dir build -C Release
```

Нужны CMake от 3.21 и Visual Studio 2022 или Build Tools с C++ и Windows SDK.

## Шейдер

`shaders/Planet.hlsl` компилируется в рантайме, сборка его не проверяет. Проверяйте
компилятором HLSL с теми же макросами, что и движок: SIDE, GRID, DENSITY, SUB, SEA_CELLS,
DETAIL, OUTER_RADIUS, BANK_BITS, SURFACE_LIST, SURFACE_BASE, SURFACE_TRIM, SURFACE_SLOTS.

## Уборка

Папка `build/` и файлы в `%TEMP%`, созданные для проверки, после работы удаляются.
`out/` и `preview/` — рабочие каталоги, их не трогать.

## Стиль

Исходники плотные: короткие имена, длинные строки. Форматирование и линт оставлены CI,
вручную не переформатировать.
