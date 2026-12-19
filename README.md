# PortProtonQt для Android

Один запуск GitHub Actions собирает **AArch64 AppImage** из ветки `main` репозитория [linux-gaming-ru/PortProtonQt](https://github.com/linux-gaming-ru/PortProtonQt) и **два APK ARM64** с тем же AppImage внутри — для Adreno и PowerVR. APK использует код Linux-рантайма и запуска приложений из зафиксированной ревизии [DroidDeck](https://github.com/Droid-Deck/DroidDeck)

Android-оболочка собирается в облегчённом профиле: без магазинов DroidDeck и трекинга рук. В обоих APK остаются PRoot, DirectAudio и фикс совместимости DroidDeck для DiRT 3 и DiRT Showdown. Пакет PowerVR (~32 МиБ) вложен только в вариант PowerVR. Gamescope, выбор видеодрайверов, HUD, геймпад и клавиатура остаются в Linux-сессии.

## Как редактировать темы и Custom Data на Android

Закройте PortProtonQt и откройте **Настройка → Темы и Custom Data** в Android-оболочке. Нажмите **Экспорт** для нужного раздела и через системный проводник выберите или создайте `Download/PortProtonQt`. Экспорт создаст в выбранной папке отдельный каталог `themes` или `custom_data`.

После редактирования нажмите **Импорт** для того же раздела и выберите сам каталог `themes` или `custom_data`, а не его родительскую папку. После подтверждения одноимённые файлы будут заменены, остальные останутся на месте. Импортируйте только доверенные файлы и затем снова откройте PortProtonQt. Доступ к `Android/data` и root не нужны.

## Патчи сборки

- `appimage-android.patch` — изменения в исходниках PortProtonQt для сборки AppImage.
- `droiddeck-android.patch` — общие изменения Android-оболочки DroidDeck. В начале патча указаны базовый коммит и назначение изменений по файлам.
- `droiddeck-adreno.patch` — применяется поверх общего патча только для Adreno: исключает PowerVR из APK и проверяет, что он туда не попал.

Новые Kotlin-файлы и Android-ресурсы лежат отдельно в `assets/droiddeck/app/src/main/`, с той же структурой каталогов, что и в DroidDeck. `build-apk.sh` применяет патчи и копирует эти файлы во временный checkout; исходный checkout DroidDeck не меняется.

## Как не скачивать Linux-среду после переустановки

На Android 10 и новее после загрузки и проверки приложение сохраняет архив `linuxfs-*.tar.zst` в общей папке **Download/PortProtonQt**. Перед удалением приложения убедитесь, что файл там есть. После переустановки откройте **Настройка → Обзор → Среда выполнения Linux → Восстановить Linux-среду из файла**. Выберите сохранённый архив

Архив содержит исходную Linux-среду, **не** сохранения, Wine-префиксы или настройки приложения
