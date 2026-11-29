# Sable 2.0.6 — обзор архитектуры (по структуре jar; код не копировался)

Только описание КОНЦЕПЦИЙ для собственной реализации. См. лицензионное предупреждение в HANDOFF_NOTES.md (PolyForm Shield).

## Состав
- Мод NeoForge 1.21.1, зависимости: flywheel, create. В jarjar: `sable-rapier` (Java-обвязка + нативные бинарники Rapier
  в `natives/sable_rapier/*.zip.l4z`, слегка модифицированный Rapier: github.com/ryanhcode/rapier), `sable-companion`, `veil`.
- ~826 классов. Физика подключается через `PhysicsPipelineProvider` (есть `none/StaticPhysicsPipeline` — заглушка без физики).

## Ключевые концепции (пригодятся для своей архитектуры)
- **SubLevel** (Server/Client) — «под-мир» с собственным набором блоков, движущийся как твёрдое тело. Хранится в **Plot**
  (участок блоков, вынесенный в отдельную область мира; ServerLevelPlot / chunk holder). У вашего аддона аналог уже есть:
  `PLOT_DIMENSION "phys:plots"` в config.js.
- **Физический конвейер**: `PhysicsPipeline` + `PhysicsPipelineBody`, объекты: `BoxPhysicsObject`, `RopePhysicsObject`, произвольные.
  Коллайдеры из блоков: `VoxelColliderData`, `VoxelNeighborhoodState` (воксельная окрестность).
- **Массы**: `MassData`, `MassTracker` (пересчёт массы/центра/инерции при изменении блоков).
- **Силы**: `ForceGroup`/`ForceGroups`/`QueuedForceGroup`/`ForceTotal` — силы складываются по группам и применяются за шаг.
- **Ограничения (joints)**: Fixed, Free, Rotary, Generic (оси) — основа подшипников, шарниров, пропеллерных подшипников.
- **Плавучесть/подъём**: `FloatingBlockMaterial/Cluster/Controller/Data` + data-driven свойства блоков
  (`physics_block_properties/*.json`: `sable:floating_material`, `sable:floating_scale`). Aeronautics только объявляет материалы
  (simple_drag, levitite) и силы пропеллеров/шаров.
- **Конфиг мира**: `DimensionPhysics` (гравитация и кривые по измерениям, `BezierResourceFunction`).
- **Колбэки столкновений блоков**: хрупкие, взрывные, колокол, улей (`FragileBlockCallback` и т.п.).
- **Реакционные колёса** (`ReactionWheelManager`) — момент без опоры (гироскопы).
- Сеть: отдельные UDP/TCP пакеты синхронизации поз; рендер sublevel'ов со своим мешером/шейдерами (Veil/Flywheel).
- Столкновение сущностей/игроков с sublevel'ами и «прилипание» игроков — набор миксинов.

## Что это значит для Bedrock
- Нативный Rapier — это Rust: подходит для плагина LeviLamina (C++ + Rust через FFI), НЕ для Script API.
- В чистом Script API нет своих тел и коллайдеров: приходится эмулировать (entities как «фантомные» коллайдеры и блоки-сущности),
  что и делает текущий аддон (phys:block, phys:part, phys:collider, шаг ≤6 мс, SUBSTEPS 2, MAX_BLOCKS 256).
- Рекомендация к проверке в шаге 3: гибрид — ядро физики на Rapier (Apache-2.0) в плагине LeviLamina, Script API только для UI/контента.
