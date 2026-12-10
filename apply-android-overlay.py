#!/usr/bin/env python3
"""Apply the PortProtonQt overlay to a disposable DroidDeck checkout."""

import os
from pathlib import Path
import shutil
import sys


def apply(root: Path) -> None:
    app = root / "app"
    src = app / "src/main"
    code = src / "java/com/droiddeck/launcher"

    def replace(path: Path, old: str, new: str) -> None:
        text = path.read_text(encoding="utf-8")
        if text.count(old) != 1:
            raise SystemExit(f"Unexpected DroidDeck source in {path}: {old!r}")
        path.write_text(text.replace(old, new), encoding="utf-8")

    def cut(path: Path, start: str, end: str | None = None) -> None:
        text = path.read_text(encoding="utf-8")
        if text.count(start) != 1 or (end is not None and text.count(end) != 1):
            raise SystemExit(f"Unexpected DroidDeck source in {path}: {start!r}")
        first = text.index(start)
        last = text.index(end, first + len(start)) if end else len(text)
        path.write_text(text[:first] + text[last:], encoding="utf-8")

    # Keep package IDs (BuildConfig is referenced by Kotlin), but publish pins
    # only for the packs required by this AppImage-only Android shell.
    replace(app / "build.gradle", '    def pack = file("build/packs/${name}.tar.zst")',
            "    if (!(name in ['proot', 'directaudio', 'powervr', 'dirt'])) {\n"
            "        return [(name): [sha256: '', size: 0L]]\n"
            "    }\n"
            '    def pack = file("build/packs/${name}.tar.zst")')
    local = root / "tools/build_local.sh"
    cut(local, 'xbox_out=', 'if [[ "${ci_components}" != 1 ]]; then\n    comet_out=')
    cut(local, '    comet_out=', '    # The NPU library is pinned')
    replace(local, 'python3 tools/powervr/fetch.py\nbash tools/packs/build.sh app/build/packs',
            '# Prepared components from upstream CI may still contain optional stores.\n'
            'rm -rf -- "${linuxfs_dir}/usr/local/lib/"droiddeck-{xbox,comet,ubisoft,rockstar,epic}\n'
            'if [[ ! -f "${linuxfs_dir}/usr/local/lib/droiddeck-dirt/ws2_32.dll" ]]; then\n'
            '    python3 tools/components/prepare.py dirt-ws2\n'
            'fi\n'
            'python3 tools/powervr/fetch.py\nbash tools/packs/build.sh app/build/packs')
    replace(local, 'python3 tools/release/runtime_inputs.py record\n',
            'python3 tools/release/runtime_inputs.py record\n'
            'if [[ -n "${GITHUB_OUTPUT:-}" ]]; then\n'
            '    printf "runtime-prepared=true\\n" >> "$GITHUB_OUTPUT"\n'
            'fi\n')
    packs = root / "tools/packs/build.sh"
    cut(packs, '# shellcheck source=tracking/release.env', '# shellcheck source=zstd/release.env')
    cut(packs, 'mkdir "$work/tracking"', 'mkdir "$work/proot"')
    cut(packs, 'pack tracking ', 'pack powervr ')
    cut(packs, '[ ! -f "$linuxfs/droiddeck-ubisoft/', None)
    replace(packs, 'pack powervr "$repo/app/src/main/assets/hybris" runtime.tzst version.txt\n',
            'pack powervr "$repo/app/src/main/assets/hybris" runtime.tzst version.txt\n'
            'pack dirt "$linuxfs/droiddeck-dirt" ws2_32.dll\n')
    manifest = root / "tools/release/runtime_inputs.py"
    cut(manifest, "    paths += ['assets/linuxfs/usr/local/lib/droiddeck-comet/", "    paths += ['assets/linuxfs/' + name for name in\n")
    replace(manifest, "    paths += ['assets/hybris/runtime.tzst', 'assets/hybris/version.txt']",
            "    paths += ['assets/hybris/runtime.tzst', 'assets/hybris/version.txt',\n"
            "              'assets/linuxfs/usr/local/lib/droiddeck-dirt/ws2_32.dll']")
    replace(manifest,
            "PACK_NAMES = ['proot', 'directaudio', 'tracking', 'xbox', 'comet', 'butler', 'powervr', 'ubisoft', 'rockstar', 'dirt', 'epic']",
            "PACK_NAMES = ['proot', 'directaudio', 'powervr', 'dirt']")
    replace(manifest,
            "    packs = {name: pack_digests(root, name) for name in PACK_NAMES\n"
            "             if name not in ('ubisoft', 'rockstar', 'dirt', 'epic') or (root / PACKS / (name + '.tar.zst')).is_file()}",
            "    packs = {name: pack_digests(root, name) for name in PACK_NAMES}")
    replace(manifest,
            "            if library.rsplit('/', 1)[1] not in packs['tracking']:\n"
            "                raise ValueError('Tracking pack missing ' + library)\n", '')
    replace(manifest, '        names = set(package.namelist())\n',
            '        names = set(package.namelist())\n'
            '        for pack in PACK_NAMES:\n'
            '            with package.open(f"assets/packs/{pack}.tar.zst") as bundled:\n'
            '                if hashlib.file_digest(bundled, "sha256").hexdigest() != digest(root / PACKS / (pack + ".tar.zst")):\n'
            '                    raise ValueError("APK carries a stale bundled pack: " + pack)\n')
    replace(app / "build.gradle", "if (!ciBuild) {\n    def stageLocalPacks",
            "// PortProtonQt bundles its runtime packs in CI too.\n    def stageLocalPacks")
    replace(app / "build.gradle", "    tasks.named('preBuild').configure { dependsOn(stageLocalPacks) }\n}",
            "    tasks.named('preBuild').configure { dependsOn(stageLocalPacks) }")

    if os.environ.get("PPQT_GPU_VARIANT") == "adreno":
        # Keep the build-time PowerVR pack and its pin, but do not ship it
        # in the Adreno APK. All other packs keep their integrity checks.
        stage_packs = "from(layout.buildDirectory.dir('packs')) { include '*.tar.zst'"
        replace(app / "build.gradle", stage_packs + " }",
                stage_packs + "; exclude 'powervr.tar.zst' }")
        replace(manifest, '        for pack in PACK_NAMES:\n',
                '        if "assets/packs/powervr.tar.zst" in names:\n'
                '            raise ValueError("Adreno APK unexpectedly carries the PowerVR pack")\n'
                '        for pack in PACK_NAMES:\n'
                '            if pack == "powervr":\n'
                '                continue\n')

    # Use PRoot for both AppImage extraction and the session. On Android the
    # native guest failed to exec dwarfsextract and later lost libddexec.so
    # when starting AppRun through a nested guest worker.
    native_guest = code / "runtime/NativeGuest.kt"
    replace(native_guest, '    fun enabled(context: Context): Boolean =\n'
            '        available(LinuxRuntime.rootDir(context))',
            '    fun enabled(context: Context): Boolean = false')
    replace(native_guest, '    fun nextSession(context: Context): Boolean =\n'
            '        willRun(LinuxRuntime.rootDir(context), LinuxRuntime.isInstalled(context))',
            '    fun nextSession(context: Context): Boolean = false')
    replace(code / 'session/SessionService.kt',
            '            val reason = if (NativeGuest.loader(root) == null) "missing glibc loader" else "missing native hook"\n'
            '            Log.i(TAG, "guest runtime: using PRoot ($reason)")',
            '            Log.i(TAG, "guest runtime: using PRoot (PortProtonQt AppImage compatibility)")')
    replace(code / 'session/SessionService.kt', '        guest.add("DD_STEAM_LANGUAGE=" + SteamLanguage.forLocale(',
            '        if (SessionState.mode == MODE_RUN && SessionState.program == com.droiddeck.launcher.runtime.AppImageManager.LAUNCHER) {\n'
            '            val appLocale = com.droiddeck.launcher.core.AppLanguage.effective(this)\n'
            '            DesktopLocale.language(appLocale)?.let { guest.add("LANGUAGE=$it") }\n'
            '        }\n'
            '        guest.add("DD_STEAM_LANGUAGE=" + SteamLanguage.forLocale(')

    appimages = code / "runtime/AppImageManager.kt"
    replace(appimages, '{ line -> if (out.length < 2000) out.appendLine(line) }',
            '{ line ->\n'
            '                out.appendLine(line.takeLast(2000))\n'
            '                if (out.length > 6000) out.delete(0, out.length - 6000)\n'
            '            }')
    replace(appimages, 'out.lines().lastOrNull { it.isNotBlank() }?.let',
            'out.toString().trim().takeIf { it.isNotEmpty() }?.let')

    installer = code / "runtime/LinuxRuntimeInstaller.java"
    replace(installer, '            boolean ok = Downloader.downloadFile(release.url, archive, true, release.sha256, (fraction) -> {',
            '            boolean cached = archive.isFile() && release.sha256.equalsIgnoreCase(Hashes.sha256(archive));\n'
            '            boolean ok = cached || Downloader.downloadFile(release.url, archive, true, release.sha256, (fraction) -> {')
    replace(installer, '            String actual = Hashes.sha256(archive);',
            '            String actual = cached ? release.sha256 : Hashes.sha256(archive);')
    replace(installer, '                return fail("Runtime checksum mismatch", "wanted " + release.sha256 + ", got " + actual);',
            '                return fail("Runtime checksum mismatch", "wanted " + release.sha256 + ", got " + actual);\n'
            '            if (!cached) RuntimeArchive.keepDownload(context, archive);')
    shutil.copyfile(Path(__file__).with_name("RuntimeArchive.kt"), code / "runtime/RuntimeArchive.kt")
    shutil.copyfile(Path(__file__).with_name("PortProtonData.kt"), code / "runtime/PortProtonData.kt")

    replace(app / "build.gradle", 'applicationId "com.droiddeck.launcher"',
            'applicationId "ru.linux_gaming.portprotonqt"')
    replace(src / "AndroidManifest.xml", 'xmlns:tools="http://schemas.android.com/tools">',
            'xmlns:tools="http://schemas.android.com/tools"\n    android:installLocation="internalOnly">')
    replace(src / "AndroidManifest.xml", 'android:label="@string/app_name"',
            'android:label="PortProtonQt"')
    # Keep the resource IDs used by both launcher aliases and pinned shortcuts.
    icons = src / "res"
    drawables = icons / "drawable"
    drawables.mkdir(exist_ok=True)
    for layer in ("background", "foreground"):
        shutil.copyfile(Path(__file__).with_name(f"portprotonqt-launcher-{layer}.xml"),
                        drawables / f"portprotonqt_launcher_{layer}.xml")
    for variant in ("", "_light"):
        icon = icons / f"mipmap-anydpi-v26/ic_launcher{variant}.xml"
        replace(icon, f'@mipmap/ic_launcher_background{variant}', '@drawable/portprotonqt_launcher_background')
        replace(icon, f'@mipmap/ic_launcher_foreground{variant}', '@drawable/portprotonqt_launcher_foreground')
        replace(icon, '</adaptive-icon>',
                '    <monochrome android:drawable="@drawable/portprotonqt_launcher_foreground" />\n'
                '</adaptive-icon>')
    screen = code / "ui/FrontEndScreen.kt"
    replace(screen, '    val onRuntime: () -> Unit,',
            '    val onRuntime: () -> Unit,\n    val onRestoreRuntime: () -> Unit = {},\n'
            '    val onPortProtonData: (themes: Boolean, importing: Boolean) -> Unit = { _, _ -> },')
    replace(screen, '    val onDesktop: () -> Unit,',
            '    val onDesktop: () -> Unit,\n    val onPortProton: () -> Unit = {},')
    replace(screen, 'mutableStateOf(if (s.shortcutPicker) "games" else if (NavTabs.place(s, "steam") == TabPlace.HIDDEN) navigationKeys(s).first { it != "components" } else "steam")',
            'mutableStateOf(if (s.shortcutPicker) "games" else "desktop")')
    replace(screen, '            com.droiddeck.launcher.core.AppUiPrefs.HOME_PAGE_APPS -> {\n'
            '                // Home lands on the apps page itself, so a page open over the rail (Components, Performance) closes first.',
            '            "desktop", com.droiddeck.launcher.core.AppUiPrefs.HOME_PAGE_APPS -> {')
    replace(code / "ui/NavTabs.kt",
            '        "agent" -> AgentHost.available\n        else -> true',
            '        "desktop", "android-apps", "setup" -> true\n'
            '        "games" -> s.shortcutPicker\n'
            '        else -> false')
    nav = code / "ui/NavTabs.kt"
    replace(nav, 'import com.droiddeck.launcher.agent.AgentHost\n', '')
    cut(nav, '    fun place(s: FrontEndState, key: String): TabPlace = when {', '    fun listed(s: FrontEndState)')
    replace(nav, '    fun listed(s: FrontEndState)',
            '    fun place(s: FrontEndState, key: String): TabPlace = if (available(s, key)) TabPlace.BAR else TabPlace.HIDDEN\n\n'
            '    fun listed(s: FrontEndState)')
    replace(nav, 'fun more(s: FrontEndState) = listed(s).filter { place(s, it) == TabPlace.MORE }',
            'fun more(s: FrontEndState): List<String> = emptyList()')
    replace(nav, 'fun bar(s: FrontEndState): List<String> = listed(s).filter { place(s, it) == TabPlace.BAR } + MORE',
            'fun bar(s: FrontEndState): List<String> = listed(s)')
    desktop = code / "ui/DesktopPage.kt"
    replace(desktop, '    val open = if (s.desktopInstalled) stringResource(R.string.content_open_desktop) else stringResource(R.string.content_install_open_desktop)',
            '    val open = stringResource(if (s.ready) R.string.ppqt_open else R.string.ppqt_install_runtime)')
    replace(desktop, 'onOpen = a.onDesktopSettings, onPrimary = a.onDesktop,',
            'onOpen = a.onDesktopSettings, onPrimary = a.onPortProton,')
    replace(desktop, 'stringResource(R.string.rail_desktop), fontSize = if (short)',
            '"PortProtonQt", fontSize = if (short)')
    replace(desktop, 'import androidx.compose.material.icons.outlined.DesktopWindows\n',
            'import androidx.compose.material.icons.outlined.DesktopWindows\n'
            'import androidx.compose.material.icons.outlined.Memory\n')
    replace(desktop, 'import androidx.compose.material.icons.outlined.Storefront\n', '')
    replace(desktop, '                HeroIconButton(Icons.Outlined.Storefront, stringResource(R.string.flathub_name), FlathubTeal, "desktop:flathub") { at -> openFrom(at, null, "store") }',
            '                HeroIconButton(Icons.Outlined.Memory, stringResource(R.string.comp_gpu_drivers), null, "desktop:gpu") {\n'
            '                    a.onComponentsTab(GPU_TAB)\n'
            '                }')
    replace(desktop, 'modifier: Modifier, onSelect: (String) -> Unit) {\n    val ctx = LocalContext.current\n    val density = LocalDensity.current',
            'modifier: Modifier) {')
    content = code / "ui/FrontEndContent.kt"
    replace(content, 'DesktopPage(s, a, modifier, onSelect)', 'DesktopPage(s, a, modifier)')
    cut(desktop, '    LaunchedEffect(Unit) { UserAppsState.refresh(ctx) }', '    val mode = SessionService.MODE_DESKTOP')
    cut(desktop, '    fun openFrom(at: Rect?, art: Any?, page: String) {', '    LiftHero(')
    replace(desktop, 'DesktopWall(installed.map { it.iconRes } + apps.mapNotNull { it.icon })', 'DesktopWall(emptyList())')
    cut(desktop, '        scrim = { lifted ->', '        words = {')
    replace(desktop, '        words = {', '        scrim = { WallFade() },\n        words = {')
    cut(desktop, '                HeroIconButton(Icons.Filled.Add, stringResource(R.string.user_apps_add)', '            }\n        },\n        rows = { tab ->')
    cut(desktop, '    if (adding && !s.busy) AddAppDialog(', '\n}\n\n@Composable\nprivate fun compactDesktop')

    home = code / "HomeActivity.kt"
    replace(home, 'import com.droiddeck.launcher.session.SessionService\n', '')
    replace(home, '        routeHome()\n',
            '        if (HomeApp.isHomeScreenEnabled(this)) routeHome() else finish()\n')
    replace(home, '''        val destination = if (HomeApp.isActiveSteamSession() && !SessionState.pipActive) {
            Intent(this, SessionActivity::class.java)
                .setAction(SessionService.ACTION_HOME_GUIDE)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP)
        } else {
            Intent(this, FrontEndActivity::class.java)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP)
                .apply {
                    val page = com.droiddeck.launcher.core.AppUiPrefs.homePage(this@HomeActivity)
                    if (page != com.droiddeck.launcher.core.AppUiPrefs.HOME_PAGE_STEAM) {
                        putExtra(com.droiddeck.launcher.stores.download.StoreDownloadService.EXTRA_NAV, page)
                    }
                }
        }
        if (SessionState.pipActive && destination.component?.className == FrontEndActivity::class.java.name) HomeApp.showFrontEnd(this, destination)''',
            '''        val destination = Intent(this, FrontEndActivity::class.java)
            .setAction("$packageName.action.HOME")
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP)
            .putExtra(com.droiddeck.launcher.stores.download.StoreDownloadService.EXTRA_NAV, "desktop")
        if (SessionState.pipActive) HomeApp.showFrontEnd(this, destination)''')

    setup = code / "ui/FrontEndSetup.kt"
    replace(setup, '''                                    ChoiceRow(
                                        host, "home-page", stringResource(R.string.setup_home_page), stringResource(R.string.setup_home_page_hint),
                                        com.droiddeck.launcher.core.AppUiPrefs.homePageOptions.map { (value, label) -> value to stringResource(label) },
                                        s.homePage, onPick = a.onHomePage,
                                    )
''', '')
    replace(setup, '''                                ToggleRow(host, "low-storage-warning", stringResource(R.string.setup_low_storage_warning), stringResource(R.string.setup_low_storage_warning_hint),
                                    s.lowStorageWarning, onChange = a.onLowStorageWarning)
''', '')
    replace(setup, 'stringResource(R.string.setup_language), stringResource(R.string.setup_language_hint)',
            'stringResource(R.string.setup_language), stringResource(R.string.ppqt_language_hint)')
    replace(setup, '    val signedIn = s.offlineAccount != null\n', '')
    replace(setup, 'listOf(gpuOk, runtimeOk, !limitBlocks, signedIn)', 'listOf(gpuOk, runtimeOk, !limitBlocks)')
    replace(setup, '                        OnboardingCard(limitBlocks, a.onShowPhantomGate)\n', '')
    cut(setup, '                        val accountCheck: @Composable (Boolean) -> Unit = { divider ->', '                        val all = listOf(gpuCheck, runtimeCheck, limitCheck, accountCheck)')
    replace(setup, 'listOf(gpuCheck, runtimeCheck, limitCheck, accountCheck)', 'listOf(gpuCheck, runtimeCheck, limitCheck)')
    replace(setup, '                                s.offlineAccount?.takeIf { it.isNotEmpty() }?.let { stringResource(R.string.setup_ready_signed_in, it) },\n', '')
    replace(setup, '                        SteamIntegrationGroup(s.integration, s.integrationFocus, a.onIntegration, a.onIntegrationAppInfo, a.onIntegrationLocation, collapsible = true)\n', '')
    replace(setup, '                        SettingsGroup(stringResource(R.string.setup_runtime)) { runtimeCheck(false) }',
            '                        SettingsGroup(stringResource(R.string.setup_runtime)) {\n'
            '                            runtimeCheck(false)\n'
            '                            SecondaryButton(stringResource(R.string.ppqt_restore_runtime), compact = true,\n'
            '                                enabled = s.available != null && !s.busy && !s.runtimeActionsBlocked && !s.sessionRunning,\n'
            '                                onClick = a.onRestoreRuntime)\n'
            '                        }\n'
            '                        SettingsGroup(stringResource(R.string.ppqt_data_title)) {\n'
            '                            val canTransfer = s.installed != null && !s.busy && !s.runtimeActionsBlocked && !s.sessionRunning\n'
            '                            for (themes in listOf(true, false)) {\n'
            '                                val name = stringResource(if (themes) R.string.ppqt_data_themes else R.string.ppqt_data_custom)\n'
            '                                SecondaryButton(stringResource(R.string.ppqt_data_export, name), compact = true,\n'
            '                                    enabled = canTransfer, onClick = { a.onPortProtonData(themes, false) })\n'
            '                                SecondaryButton(stringResource(R.string.ppqt_data_import, name), compact = true,\n'
            '                                    enabled = canTransfer, onClick = { a.onPortProtonData(themes, true) })\n'
            '                            }\n'
            '                        }')
    # PortProtonQt owns game artwork and downloads; this shell has no Steam
    # interface or smart-glasses settings. Keep the search index in sync.
    replace(setup, 'import com.droiddeck.launcher.core.DownloadSource\n', '')
    replace(setup, 'import com.droiddeck.launcher.stores.download.StoreDownloadTier\n', '')
    replace(setup, 'private val GLASSES_TAB = SettingsSection.GLASSES.ordinal\n', '')
    replace(setup, '                    GLASSES_TAB -> GlassesSetupPanel()\n', '')
    cut(setup, '    var editSgdbKey by remember { mutableStateOf(false) }',
        '    val tabs = SettingsSection.entries.map { stringResource(it.title) }')
    cut(setup, '                        val art: @Composable () -> Unit = {',
        '                        BoxWithConstraints(Modifier.fillMaxWidth()) {\n'
        '                            if (maxWidth >= 840.dp')
    replace(setup, 'Column(Modifier.weight(1f)) { look(); art(); download() }',
            'Column(Modifier.weight(1f)) { look() }')
    replace(setup, '} else Column { device(); look(); art(); download() }',
            '} else Column { device(); look() }')
    cut(code / 'ui/PerformanceDialog.kt',
        '        SettingsGroup(stringResource(R.string.perf_steam_ui)) {',
        '        if (embedded) SettingsGroup(stringResource(R.string.setup_performance_advanced)) {')

    index = code / 'ui/SettingsIndex.kt'
    replace(index, '    GLASSES("glasses", R.string.setup_tab_glasses),\n', '')
    for entry in (
        's(SettingsSection.OVERVIEW, R.string.setup_account, "steam", "login", "sign in")',
        's(SettingsSection.PERFORMANCE, R.string.perf_steam_ui_lite, "blur", "animations", "big picture", "slow", "mali")',
        's(SettingsSection.PERFORMANCE, R.string.perf_steam_download_pause, "downloads", "big picture", "slow", "lag")',
        's(SettingsSection.GLASSES, R.string.setup_tab_glasses, "xreal", "viture", "vr", "ar")',
        's(SettingsSection.LAUNCHER, R.string.mode_sgdb_key, "artwork", "steamgriddb")',
        's(SettingsSection.LAUNCHER, R.string.setup_low_storage_warning)',
        's(SettingsSection.LAUNCHER, R.string.setup_download_source, "mirror", "china")',
        's(SettingsSection.LAUNCHER, R.string.setup_download_proxy)',
        'SettingsEntry(SettingsPlace.TAB, R.string.setup_stores_speed, tab = "downloads", words = listOf("download", "speed", "bandwidth", "slow"))',
        'SettingsEntry(SettingsPlace.TAB, R.string.stores_parallel, tab = "downloads", words = listOf("download", "parallel", "queue", "at once"))',
        'sh(R.string.stores_tab_library, R.string.stores_tab_library, "second library", "sd card", "steam library")',
    ):
        replace(index, f'        {entry},\n', '')

    for locale, label, loading, storage, storage_hint, grant, skip, settings_error, open_app, install, language_hint in [
        ("values", "Restore Linux runtime from file", "Checking the runtime archive…",
         "Shared internal storage", "Allow file access to use games and installers from shared storage. PortProtonQt can run without it.",
         "Allow access", "Continue without access", "File access settings could not be opened.",
         "Open PortProtonQt", "Install Linux runtime", "PortProtonQt uses this language the next time it starts."),
        ("values-ru", "Восстановить Linux-среду из файла", "Проверка архива Linux-среды…",
         "Общая внутренняя память", "Разрешите доступ к файлам, чтобы открывать игры и установщики из общей памяти. PortProtonQt может работать и без этого доступа.",
         "Разрешить доступ", "Продолжить без доступа", "Не удалось открыть настройки доступа к файлам.",
         "Открыть PortProtonQt", "Установить Linux-среду", "PortProtonQt будет использовать этот язык при следующем запуске."),
    ]:
        (src / "res" / locale / "portprotonqt.xml").write_text(
            '<resources>\n'
            f'    <string name="ppqt_restore_runtime">{label}</string>\n'
            f'    <string name="ppqt_restore_runtime_check">{loading}</string>\n'
            f'    <string name="ppqt_storage_title">{storage}</string>\n'
            f'    <string name="ppqt_storage_hint">{storage_hint}</string>\n'
            f'    <string name="ppqt_storage_allow">{grant}</string>\n'
            f'    <string name="ppqt_storage_skip">{skip}</string>\n'
            f'    <string name="ppqt_storage_settings_error">{settings_error}</string>\n'
            f'    <string name="ppqt_open">{open_app}</string>\n'
            f'    <string name="ppqt_install_runtime">{install}</string>\n'
            f'    <string name="ppqt_language_hint">{language_hint}</string>\n'
            '</resources>\n', encoding="utf-8")
    for locale, labels in {
        "values": (
            "Themes and Custom Data", "Themes", "Custom Data", "Export: %1$s", "Import: %1$s",
            "Copy the contents of the selected folder to %1$s? Files with the same name will be replaced. Only import files you trust.",
            "Copying PortProtonQt files…", "PortProtonQt files copied.", "Could not finish copying: %1$s",
        ),
        "values-ru": (
            "Темы и Custom Data", "Темы", "Custom Data", "Экспорт: %1$s", "Импорт: %1$s",
            "Скопировать содержимое выбранной папки в раздел «%1$s»? Одноимённые файлы будут заменены. Импортируйте только файлы из доверенных источников.",
            "Копирование файлов PortProtonQt…", "Файлы PortProtonQt скопированы.", "Не удалось завершить копирование: %1$s",
        ),
    }.items():
        strings = "".join(
            f'    <string name="ppqt_data_{key}">{label}</string>\n'
            for key, label in zip(("title", "themes", "custom", "export", "import", "confirm", "copying", "done", "failed"), labels)
        )
        replace(src / "res" / locale / "portprotonqt.xml", '</resources>', strings + '</resources>')
    # Exclude these pages from both navigation and Arrange pages, even with a saved layout.
    drawer_pages = code / "ui/SessionDrawerPage.kt"
    replace(drawer_pages, '    DrawerPages.order.filter {\n',
            '    DrawerPages.order.filter {\n'
            '        it != SessionDrawerPage.VR && it != SessionDrawerPage.GAMES &&\n')
    drawer_test = app / "src/test/java/com/droiddeck/launcher/ui/SessionDrawerPageTest.kt"
    replace(drawer_test, 'navigationRunsControllerPerformanceFrameGenDisplayEffectsGameSessionMore',
            'navigationRunsControllerPerformanceFrameGenDisplayEffectsSessionMore')
    replace(drawer_test, '        assertEquals(DrawerPages.arrange(emptyList()).strip(), pages.strip())\n',
            '        assertFalse(SessionDrawerPage.GAMES in offeredDrawerPages())\n'
            '        assertFalse(SessionDrawerPage.VR in offeredDrawerPages())\n')
    replace(drawer_test, 'SessionDrawerPage.DISPLAY, SessionDrawerPage.EFFECTS, SessionDrawerPage.GAMES,',
            'SessionDrawerPage.DISPLAY, SessionDrawerPage.EFFECTS,')
    replace(drawer_test, 'vrAchievementsAndTheAgentStartInsideMore', 'achievementsAndTheAgentStartInsideMore')
    replace(drawer_test, 'listOf(SessionDrawerPage.VR, SessionDrawerPage.ACHIEVEMENTS, SessionDrawerPage.AGENT)',
            'listOf(SessionDrawerPage.ACHIEVEMENTS, SessionDrawerPage.AGENT)')
    replace(drawer_test, '        assertEquals(SessionDrawerPage.MORE, pages.tabFor(SessionDrawerPage.VR))\n', '')
    replace(drawer_test, '        assertEquals(SessionDrawerPage.GAMES, pages.tabFor(SessionDrawerPage.GAMES))\n', '')
    replace(drawer_test, '        assertEquals(listOf(SessionDrawerPage.VR), sessionDrawerPages(hasAgent = false).inMore())',
            '        assertTrue(sessionDrawerPages(hasAgent = false).inMore().isEmpty())')

    # Keep both supported engines. Read old LSFG selections as Off without rewriting preferences.
    frame_gen_menu = code / "ui/FrameGenMenu.kt"
    replace(frame_gen_menu, 'listOf(FrameGen.ENGINE_LSFG to "LSFG", FrameGen.ENGINE_DDFG',
            'listOf(FrameGen.ENGINE_DDFG')
    replace(frame_gen_menu,
            '            (2..4).forEach { add(FrameGen.Mode(FrameGen.ENGINE_LSFG, it)) }\n'
            '            FrameGen.ADAPTIVE_TARGETS.forEach { add(FrameGen.Mode(FrameGen.ENGINE_LSFG, target = it)) }\n', '')
    replace(code / "gpu/FrameGen.kt", '        val target = prefs.getInt(gamePrefix + "target", 0)\n',
            '        if (engine == ENGINE_LSFG) return Mode.OFF\n')
    replace(code / "gpu/FrameGen.kt",
            '        if (engine == ENGINE_LSFG && target in ADAPTIVE_TARGETS) return Mode(engine, target = target, npu = npu)\n', '')

    frame_gen_test = app / "src/test/java/com/droiddeck/launcher/gpu/FrameGenTest.kt"
    replace(frame_gen_test, 'adaptiveTargetIsKept', 'savedAdaptiveLsfgIsOff')
    replace(frame_gen_test, 'assertEquals(FrameGen.Mode(FrameGen.ENGINE_LSFG, target = 90), FrameGen.mode(context))',
            'assertEquals(FrameGen.Mode.OFF, FrameGen.mode(context))')
    replace(frame_gen_test, 'fixedMultiplierReplacesATarget', 'savedFixedLsfgIsOff')
    replace(frame_gen_test, 'assertEquals(FrameGen.Mode(FrameGen.ENGINE_LSFG, 3), FrameGen.mode(context))',
            'assertEquals(FrameGen.Mode.OFF, FrameGen.mode(context))')
    replace(frame_gen_test, 'val global = FrameGen.Mode(FrameGen.ENGINE_LSFG, target = 90)\n',
            'val global = FrameGen.Mode(FrameGen.ENGINE_ZEROFG, 4)\n')
    cut(frame_gen_test, '    @Test fun theNpuIsOffUntilPicked()',
        '    @Test fun switchingFrameGenerationOffKeepsTheNpuChoice()')
    replace(frame_gen_test, '    @Test fun switchingFrameGenerationOffKeepsTheNpuChoice()',
            '    @Test fun savedGameLsfgOverrideIsOffUntilCleared() {\n'
            '        val global = FrameGen.Mode(FrameGen.ENGINE_DDFG, 3)\n'
            '        FrameGen.set(context, global)\n'
            '        FrameGen.setForGame(context, "12345", FrameGen.Mode(FrameGen.ENGINE_LSFG, 2, npu = true))\n'
            '        assertEquals(FrameGen.Mode.OFF, FrameGen.mode(context, "12345"))\n'
            '        assertEquals(global, FrameGen.mode(context))\n'
            '        FrameGen.clearGame(context, "12345")\n'
            '        assertEquals(global, FrameGen.mode(context, "12345"))\n'
            '    }\n\n'
            '    @Test fun switchingFrameGenerationOffKeepsTheNpuChoice()')

    # PortProtonQt manages its own runners; the Android components page is
    # only for device-wide GPU drivers.
    components = code / "ui/ComponentsPage.kt"
    replace(components, 'internal val LAYERS = listOf(GPU_TAB, PROTON_TAB, "dxvk", "vkd3d", "fex")',
            'internal val LAYERS = listOf(GPU_TAB)')
    replace(components, '    var narrowOpen by rememberSaveable { mutableStateOf<String?>(null) }',
            '    var narrowOpen by rememberSaveable { mutableStateOf<String?>(null) }\n'
            '    if (narrowOpen != null && narrowOpen !in LAYERS) narrowOpen = null')
    cut(components, '        Spacer(Modifier.height(6.dp))\n        StackHeading(stringResource(R.string.comp_this_proton))',
        '    }\n}\n\n@Composable\nprivate fun StackHeading(')
    replace(components, '    val pal = LocalPalette.current\n    val original = stringResource(R.string.comp_tag_original)',
            '    val original = stringResource(R.string.comp_tag_original)')
    # Do not start DroidDeck's Steam/Proton bootstrap from background checks.
    replace(code / "ProtonMenu.kt", '                ensureAutoUpdates()\n                ensureSteamClient()\n', '')
    activity = code / "FrontEndActivity.kt"
    replace(activity, '            SessionPrefs.STARTUP_STEAM -> startSteamSession()\n', '')
    replace(activity, '            val appsTabShown = "android-apps" !in com.droiddeck.launcher.ui.NavTabs.hidden\n'
            '            androidx.compose.runtime.LaunchedEffect(appsTabShown) { if (appsTabShown && androidApps.isEmpty()) refreshAndroidApps() }',
            '            androidx.compose.runtime.LaunchedEffect(Unit) { if (androidApps.isEmpty()) refreshAndroidApps() }')
    cut(activity, '    private fun autoUpdateRuntime() {', '    private fun checkCatalog() {')
    for line in (
        '    private var catalogFresh = false',
        '        catalogFresh = false',
        '                    autoUpdateRuntime()',
        '        ui.post { autoUpdateRuntime() }',
        '            catalogFresh = true',
        '            autoUpdateRuntime()',
    ):
        replace(activity, '\n' + line + '\n', '\n')
    replace(activity, '    private val pickSessionLogExport =',
            '    private val pickRuntimeArchive = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->\n'
            '        if (uri != null) restoreRuntimeArchive(uri)\n'
            '    }\n\n'
            '    private val pickThemesImport = portProtonFolderPicker(themes = true, importing = true)\n'
            '    private val pickThemesExport = portProtonFolderPicker(themes = true, importing = false)\n'
            '    private val pickCustomImport = portProtonFolderPicker(themes = false, importing = true)\n'
            '    private val pickCustomExport = portProtonFolderPicker(themes = false, importing = false)\n\n'
            '    private val pickSessionLogExport =')
    replace(activity, '                        onRuntime = { onRuntimeButton() },',
            '                        onRuntime = { onRuntimeButton() },\n'
            '                        onRestoreRuntime = { pickRuntimeArchive.launch(arrayOf("*/*")) },\n'
            '                        onPortProtonData = { themes, importing -> openPortProtonFolder(themes, importing) },')
    replace(activity, '    private fun onRuntimeButton() {', '''    private fun openPortProtonFolder(themes: Boolean, importing: Boolean) {
        if (!canTransferPortProtonData()) return
        val picker = when {
            themes && importing -> pickThemesImport
            themes -> pickThemesExport
            importing -> pickCustomImport
            else -> pickCustomExport
        }
        picker.launch(null)
    }

    private fun canTransferPortProtonData() =
        LinuxRuntime.isInstalled(this) && !busy && !SessionState.running && !runtimeChangesBlocked()

    private fun portProtonFolderPicker(themes: Boolean, importing: Boolean) =
        registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
            if (uri != null && canTransferPortProtonData()) {
                if (importing) {
                    val category = getString(if (themes) R.string.ppqt_data_themes else R.string.ppqt_data_custom)
                    android.app.AlertDialog.Builder(this)
                        .setMessage(getString(R.string.ppqt_data_confirm, category))
                        .setNegativeButton(android.R.string.cancel, null)
                        .setPositiveButton(android.R.string.ok) { _, _ -> transferPortProtonData(uri, themes, true) }
                        .show()
                } else {
                    transferPortProtonData(uri, themes, false)
                }
            }
        }

    private fun transferPortProtonData(uri: Uri, themes: Boolean, importing: Boolean) {
        if (!canTransferPortProtonData()) return
        busy = true
        stage = getString(R.string.ppqt_data_copying)
        percent = -1
        Thread({
            val result = runCatching {
                com.droiddeck.launcher.runtime.PortProtonData.transfer(applicationContext, uri, themes, importing)
            }
            ui.post {
                busy = false
                if (isFinishing || isDestroyed) return@post
                val message = result.fold(
                    onSuccess = { getString(R.string.ppqt_data_done) },
                    onFailure = { getString(R.string.ppqt_data_failed, it.message ?: it.toString()) },
                )
                android.widget.Toast.makeText(this, message, android.widget.Toast.LENGTH_LONG).show()
            }
        }, "portproton-data").start()
    }

    private fun restoreRuntimeArchive(uri: Uri) {
        val release = available ?: return
        if (runtimeChangesBlocked()) return
        busy = true
        stage = getString(R.string.ppqt_restore_runtime_check)
        percent = -1
        Thread({
            val result = runCatching {
                com.droiddeck.launcher.runtime.RuntimeArchive.restore(applicationContext, uri, release)
            }
            ui.post {
                busy = false
                if (isFinishing || isDestroyed) return@post
                result.onSuccess { install(release) }.onFailure { error ->
                    android.widget.Toast.makeText(this, error.message ?: error.toString(), android.widget.Toast.LENGTH_LONG).show()
                }
            }
        }, "runtime-restore").start()
    }

    private fun onRuntimeButton() {''')
    replace(activity, '        com.droiddeck.launcher.session.Onboarding.onFirstRunReady = firstRunReady\n', '')
    replace(activity, 'followRuntimeOperation(onboarding = true) { listener -> LinuxRuntimeInstaller.install(this, release, listener) }',
            'followRuntimeOperation { listener -> LinuxRuntimeInstaller.install(this, release, listener) }')
    replace(activity, '                if (ok == true && LinuxRuntime.isInstalled(this)) { protons.checkUpdates(); protons.ensureSteamClient() }\n', '')
    replace(activity, '                        onDesktop = {',
            '                        onPortProton = { openPortProtonQt() },\n'
            '                        onDesktop = {')
    replace(activity, '    private fun onRuntimeButton() {', '''    private fun offerPortProtonStorageAccess(): Boolean {
        val modern = android.os.Build.VERSION.SDK_INT >= 30
        val permission = android.Manifest.permission.WRITE_EXTERNAL_STORAGE
        val granted = if (modern) android.os.Environment.isExternalStorageManager()
            else checkSelfPermission(permission) == android.content.pm.PackageManager.PERMISSION_GRANTED
        val prefs = getSharedPreferences("portprotonqt", MODE_PRIVATE)
        val skipKey = "skip_shared_storage_prompt"
        if (granted || prefs.getBoolean(skipKey, false)) return false

        android.app.AlertDialog.Builder(this)
            .setTitle(R.string.ppqt_storage_title)
            .setMessage(R.string.ppqt_storage_hint)
            .setPositiveButton(R.string.ppqt_storage_allow) { _, _ ->
                if (modern) {
                    try {
                        startActivity(Intent(android.provider.Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                            Uri.fromParts("package", packageName, null)))
                    } catch (error: android.content.ActivityNotFoundException) {
                        android.util.Log.w("PortProtonQt", "Shared storage settings unavailable", error)
                        android.widget.Toast.makeText(this, R.string.ppqt_storage_settings_error, android.widget.Toast.LENGTH_LONG).show()
                    }
                } else {
                    requestPermissions(arrayOf(permission), 0x5050)
                }
            }
            .setNegativeButton(R.string.ppqt_storage_skip) { _, _ ->
                prefs.edit().putBoolean(skipKey, true).apply()
                openPortProtonQt()
            }
            .show()
        return true
    }

    private fun openPortProtonQt() {
        if (busy || LinuxRuntimeInstaller.isBusy()) return
        if (offerPortProtonStorageAccess()) return
        if (!LinuxRuntime.isInstalled(this)) {
            onRuntimeButton()
            return
        }
        busy = true
        stage = "Preparing PortProtonQt…"
        percent = -1
        Thread({
            val result = runCatching {
                com.droiddeck.launcher.runtime.BundledPortProton.prepare(applicationContext) { progress ->
                    ui.post { stage = progress }
                }
            }.onFailure { error ->
                android.util.Log.e("PortProtonQt", "Bundled AppImage preparation failed", error)
            }
            ui.post {
                busy = false
                if (isFinishing || isDestroyed) return@post
                result.onSuccess { item ->
                    com.droiddeck.launcher.store.UserAppsState.refresh(this)
                    val args = arrayOf(item.guestDir)
                    startSession(Intent(this, SessionActivity::class.java)
                        .putExtra(SessionService.EXTRA_MODE, SessionService.MODE_RUN)
                        .putExtra(SessionService.EXTRA_PROGRAM, com.droiddeck.launcher.runtime.AppImageManager.LAUNCHER)
                        .putExtra(SessionService.EXTRA_PROGRAM_ARGS, args))
                }.onFailure { error ->
                    val dialog = android.app.AlertDialog.Builder(this)
                        .setTitle("PortProtonQt")
                        .setMessage(error.message ?: error.toString())
                        .setPositiveButton(android.R.string.ok, null)
                        .show()
                    dialog.findViewById<android.widget.TextView>(android.R.id.message)?.setTextIsSelectable(true)
                }
            }
        }, "portprotonqt-import").start()
    }

    private fun onRuntimeButton() {''')
    shutil.copyfile(Path(__file__).with_name("BundledPortProton.kt"), code / "runtime/BundledPortProton.kt")


if __name__ == "__main__":
    apply(Path(sys.argv[1]))
