# nbt-next-carplay

Apple CarPlay на штатной голове BMW NBT (не EVO) через свисток Carlinkit CPC200-CCPA: картинка на штатном экране, звук через голову, управление шайбой iDrive и кнопками руля.

## Состав

| Путь | Что это |
|---|---|
| `daemon/` | Демон `cpd`: видео, звук, шайба |
| `plugin/` | Плагин интерфейса головы: пункт «CarPlay» в «Мультимедиа» и блокировка шайбы для меню BMW |
| `build.sh` | Сборка и тесты |

## Сборка

Нужен репозиторий `nbt-toolchain` рядом с этим (или путь в переменной `NBT_TC`), плюс `python3`, `clang`, `ld.lld`, `g++`.

```
./build.sh daemon    # out/cpd
./build.sh plugin    # out/NbtCarPlay.tar
./build.sh test      # сценарии плагина на стенде
```
