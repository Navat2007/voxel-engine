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
компилятором HLSL из Windows SDK (`fxc.exe`) с теми же макросами, что и движок:

    SIDE=8192 GRID=256 DENSITY=2 SUB=5 SEA_CELLS=15360 DETAIL=400 OUTER_RADIUS=1816
    BANK_BITS=27 SURFACE_BASE=64 SURFACE_TRIM=4 SURFACE_SLOTS=15 MAX_LAND=152 MIN_LAND=-78
    SURFACE_LIST=1u,2u,3u,4u,5u,6u,7u,48u,49u,50u,51u,52u,53u,54u,55u

Точки входа: `vsMain` (vs_5_0), `psMain`, `psCoverage`, `psFineCheck` (ps_5_0),
`csPatch` (cs_5_0). Флаги: `/Gis /O3`.

## Уборка

В ходе работы `build/` нужен для проверок и удаляется после завершения задачи. Файлы в
`%TEMP%`, созданные для проверки, удаляются сразу. `out/` и `preview/` — рабочие каталоги,
их не трогать.

## Стиль

Исходники плотные: короткие имена, длинные строки. CI в репозитории нет, форматирование
и линт не настроены; вручную не переформатировать.
