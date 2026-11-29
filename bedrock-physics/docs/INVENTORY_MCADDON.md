# Инвентарь Trackwork_RZ Lite 2.5.1 (Vanilla Craft) .mcaddon — поверхностный
Автор аддона: Reichsarzt Wer (boosty.to/doctorwho). Чужая работа — вопросы прав см. HANDOFF_NOTES.md.

- BP (`Trackwork_RZ_BP`): manifest min_engine 1.26.50, `@minecraft/server` 2.10.0, `@minecraft/server-ui` 2.0.0, script `scripts/main.js`.
  - scripts: `main.js` 1.4 МБ и `physics.js` 1.0 МБ (минифицированы), `config.js` (читаемый), каталоги api, blocks, cbc, contraptions,
    core, i18n, irons, ponder. Файлы в blocks/: самолёты (airplane_*), шары (balloon_flight, hot_air_*), пропеллерный подшипник,
    машины (car_*, rz_drive), верёвки (rope_simulation), массы/прочность (rz_block_mass, rz_block_strength) и т.д.
  - entities: 386 (cbc* ≈ 380: пушки/боеприпасы по семействам cbc, cbc_tp, cbc_ci, cbc_kp, cbc_tm, cbc_km), blocks: 49
    (стволы/казённики CBC, снаряды, пропеллеры, hot_air_envelope, trackwork, wheel_mount*, throttle_lever).
- RP (`Trackwork_RZ_RP`): models 11 МБ, textures 5.1 МБ, entity 2.5 МБ, sounds 2.2 МБ, animations, render_controllers, particles, ui.
- config.js (ключевое): GRAVITY -9.81, SUBSTEPS 2, STEP_BUDGET_MS 6, LINEAR_DAMPING .03, ANGULAR_DAMPING .08, MAX_BLOCKS 256,
  MAX_GRID_EXTENT 200, PLOT_DIMENSION "phys:plots", PLOT_Y 96, PLOT_MAX 24; жидкости (WATER_DENSITY 1, LAVA_DENSITY 3).

Следующий шаг: деминификация/форматирование main.js и physics.js (prettier) только для ПОНИМАНИЯ поведения; собственный код писать заново.
