//! bedrock_rigid — ядро твёрдых тел для Bedrock-мода (Rapier под капотом).
//! Собственный код проекта. Не содержит и не портирует код Sable.
//! C-API см. include/bedrock_rigid.h

use rapier3d::prelude::*;

pub struct World {
    gravity: Vector,
    params: IntegrationParameters,
    pipeline: PhysicsPipeline,
    islands: IslandManager,
    broad: BroadPhaseBvh,
    narrow: NarrowPhase,
    bodies: RigidBodySet,
    colliders: ColliderSet,
    impulse_joints: ImpulseJointSet,
    multibody_joints: MultibodyJointSet,
    soft: SoftBodySet,
    ccd: CCDSolver,
}

impl World {
    pub fn new(gx: f32, gy: f32, gz: f32) -> Self {
        let mut params = IntegrationParameters::default();
        params.dt = 1.0 / 20.0;
        Self {
            gravity: Vector::new(gx, gy, gz),
            params,
            pipeline: PhysicsPipeline::new(),
            islands: IslandManager::new(),
            broad: BroadPhaseBvh::new(),
            narrow: NarrowPhase::new(),
            bodies: RigidBodySet::new(),
            colliders: ColliderSet::new(),
            impulse_joints: ImpulseJointSet::new(),
            multibody_joints: MultibodyJointSet::new(),
            soft: SoftBodySet::new(),
            ccd: CCDSolver::new(),
        }
    }

    pub fn step(&mut self, dt: f32) {
        self.params.dt = dt;
        self.pipeline.step(
            self.gravity,
            &self.params,
            &mut self.islands,
            &mut self.broad,
            &mut self.narrow,
            &mut self.bodies,
            &mut self.colliders,
            &mut self.impulse_joints,
            &mut self.multibody_joints,
            &mut self.soft,
            &mut self.ccd,
            &(),
            &(),
        );
        // силы действуют ровно один шаг (в Rapier они иначе копятся): каждый тик задаём заново
        for (_, b) in self.bodies.iter_mut() {
            b.reset_forces(false);
            b.reset_torques(false);
        }
    }

    /// Неподвижный блок мира (AABB в мировых координатах).
    pub fn add_static_box(&mut self, min: [f32; 3], max: [f32; 3]) -> ColliderHandle {
        let he = [(max[0] - min[0]) * 0.5, (max[1] - min[1]) * 0.5, (max[2] - min[2]) * 0.5];
        let c = ColliderBuilder::cuboid(he[0], he[1], he[2])
            .translation(Vector::new(min[0] + he[0], min[1] + he[1], min[2] + he[2]))
            .friction(0.8)
            .build();
        self.colliders.insert(c)
    }

    pub fn remove_static(&mut self, h: ColliderHandle) {
        self.colliders.remove(h, &mut self.islands, &mut self.bodies, &mut self.soft, true);
    }

    /// Динамическое тело из набора блоков (целочисленные координаты ячеек, 1 блок = 1 м).
    /// Масса считается из коллайдеров (плотность * объём). Начало координат тела = (0,0,0) ячейки-сетки,
    /// затем смещается в `pos`.
    pub fn add_voxel_body(&mut self, cells: &[[i32; 3]], density: f32, pos: [f32; 3]) -> RigidBodyHandle {
        let rb = RigidBodyBuilder::dynamic()
            .translation(Vector::new(pos[0], pos[1], pos[2]))
            .linear_damping(0.03)
            .angular_damping(0.08)
            .ccd_enabled(true)
            .build();
        let h = self.bodies.insert(rb);
        for c in cells {
            let col = ColliderBuilder::cuboid(0.5, 0.5, 0.5)
                .translation(Vector::new(c[0] as f32 + 0.5, c[1] as f32 + 0.5, c[2] as f32 + 0.5))
                .density(density)
                .friction(0.7)
                .restitution(0.0)
                .build();
            self.colliders.insert_with_parent(col, h, &mut self.bodies);
        }
        h
    }

    pub fn remove_body(&mut self, h: RigidBodyHandle) {
        self.bodies.remove(
            h,
            &mut self.islands,
            &mut self.colliders,
            &mut self.impulse_joints,
            &mut self.multibody_joints,
            &mut self.soft,
            true,
        );
    }

    /// pos[3], quat[4] (x,y,z,w), linvel[3], angvel[3]
    pub fn get_state(&self, h: RigidBodyHandle) -> Option<[f32; 13]> {
        let b = self.bodies.get(h)?;
        let t = b.translation();
        let r = b.rotation();
        let v = b.linvel();
        let w = b.angvel();
        Some([t.x, t.y, t.z, r.x, r.y, r.z, r.w, v.x, v.y, v.z, w.x, w.y, w.z])
    }

    pub fn apply_force_at_point(&mut self, h: RigidBodyHandle, f: [f32; 3], world_point: [f32; 3]) {
        if let Some(b) = self.bodies.get_mut(h) {
            b.add_force_at_point(Vector::new(f[0], f[1], f[2]), Vector::new(world_point[0], world_point[1], world_point[2]), true);
        }
    }

    pub fn apply_torque(&mut self, h: RigidBodyHandle, t: [f32; 3]) {
        if let Some(b) = self.bodies.get_mut(h) {
            b.add_torque(Vector::new(t[0], t[1], t[2]), true);
        }
    }


    /// Удар палкой: блок/тело получает импульс в точке (мировые координаты).
    pub fn strike(&mut self, h: RigidBodyHandle, impulse: [f32; 3], world_point: [f32; 3]) {
        if let Some(b) = self.bodies.get_mut(h) {
            b.apply_impulse_at_point(Vector::new(impulse[0], impulse[1], impulse[2]), Vector::new(world_point[0], world_point[1], world_point[2]), true);
        }
    }

    /// Захват слизью, шаг 1: запомнить точку на теле в ЛОКАЛЬНЫХ координатах тела.
    pub fn grab_anchor(&self, h: RigidBodyHandle, world_point: [f32; 3]) -> Option<[f32; 3]> {
        let b = self.bodies.get(h)?;
        let local = b.position().inverse() * Vector::new(world_point[0], world_point[1], world_point[2]);
        Some([local.x, local.y, local.z])
    }

    /// Захват слизью, шаг 2 (каждый тик): критически демпфированная пружина к целевой точке.
    /// hertz ~4, max_accel ~60 м/с² (значения как в config.js старого аддона). Сила считается на массу,
    /// поэтому лёгкие и тяжёлые тела тянутся одинаково «по ощущению», тяжёлые ограничены max_accel.
    pub fn grab_pull(&mut self, h: RigidBodyHandle, local_anchor: [f32; 3], target: [f32; 3], hertz: f32, max_accel: f32) {
        let Some(b) = self.bodies.get_mut(h) else { return };
        let p = b.position() * Vector::new(local_anchor[0], local_anchor[1], local_anchor[2]);
        let v = b.velocity_at_point(p);
        let w = 2.0 * std::f32::consts::PI * hertz;
        let dt = self.params.dt;
        // неявная (устойчивая при больших dt) форма пружины-демпфера
        let acc = ((Vector::new(target[0], target[1], target[2]) - p) * (w * w) - v * (2.0 * w)) / (1.0 + 2.0 * w * dt + w * w * dt * dt);
        let acc = if acc.length() > max_accel { acc * (max_accel / acc.length()) } else { acc };
        let m = b.mass();
        // компенсация гравитации, чтобы тело «висело» в руке
        let f = (acc - self.gravity) * m;
        b.add_force_at_point(f, p, true);
    }

    pub fn mass(&self, h: RigidBodyHandle) -> f32 {
        self.bodies.get(h).map(|b| b.mass()).unwrap_or(0.0)
    }
    pub fn is_sleeping(&self, h: RigidBodyHandle) -> bool {
        self.bodies.get(h).map(|b| b.is_sleeping()).unwrap_or(true)
    }
}

// ---------------- C ABI ----------------
mod ffi {
    use super::*;

    fn rb_to_u64(h: RigidBodyHandle) -> u64 {
        let (i, g) = h.into_raw_parts();
        ((g as u64) << 32) | i as u64
    }
    fn rb_from_u64(v: u64) -> RigidBodyHandle {
        RigidBodyHandle::from_raw_parts((v & 0xffff_ffff) as u32, (v >> 32) as u32)
    }
    fn col_to_u64(h: ColliderHandle) -> u64 {
        let (i, g) = h.into_raw_parts();
        ((g as u64) << 32) | i as u64
    }
    fn col_from_u64(v: u64) -> ColliderHandle {
        ColliderHandle::from_raw_parts((v & 0xffff_ffff) as u32, (v >> 32) as u32)
    }

    #[no_mangle]
    pub extern "C" fn br_world_create(gx: f32, gy: f32, gz: f32) -> *mut World {
        Box::into_raw(Box::new(World::new(gx, gy, gz)))
    }
    /// # Safety: w получен из br_world_create и не освобождён.
    #[no_mangle]
    pub unsafe extern "C" fn br_world_destroy(w: *mut World) {
        if !w.is_null() { drop(Box::from_raw(w)); }
    }
    #[no_mangle]
    pub unsafe extern "C" fn br_world_step(w: *mut World, dt: f32) {
        if let Some(w) = w.as_mut() { w.step(dt); }
    }
    #[no_mangle]
    pub unsafe extern "C" fn br_add_static_box(w: *mut World, min: *const f32, max: *const f32) -> u64 {
        let w = &mut *w;
        let (a, b) = (std::slice::from_raw_parts(min, 3), std::slice::from_raw_parts(max, 3));
        col_to_u64(w.add_static_box([a[0], a[1], a[2]], [b[0], b[1], b[2]]))
    }
    #[no_mangle]
    pub unsafe extern "C" fn br_remove_static(w: *mut World, h: u64) {
        (&mut *w).remove_static(col_from_u64(h));
    }
    /// cells: массив из count троек i32 (x,y,z). pos: 3 f32.
    #[no_mangle]
    pub unsafe extern "C" fn br_add_voxel_body(w: *mut World, cells: *const i32, count: u32, density: f32, pos: *const f32) -> u64 {
        let w = &mut *w;
        let raw = std::slice::from_raw_parts(cells, count as usize * 3);
        let v: Vec<[i32; 3]> = raw.chunks_exact(3).map(|c| [c[0], c[1], c[2]]).collect();
        let p = std::slice::from_raw_parts(pos, 3);
        rb_to_u64(w.add_voxel_body(&v, density, [p[0], p[1], p[2]]))
    }
    #[no_mangle]
    pub unsafe extern "C" fn br_remove_body(w: *mut World, h: u64) {
        (&mut *w).remove_body(rb_from_u64(h));
    }
    /// out: 13 f32 (pos3, quat xyzw, linvel3, angvel3). Возвращает 1 при успехе.
    #[no_mangle]
    pub unsafe extern "C" fn br_get_state(w: *const World, h: u64, out: *mut f32) -> i32 {
        match (&*w).get_state(rb_from_u64(h)) {
            Some(s) => { std::ptr::copy_nonoverlapping(s.as_ptr(), out, 13); 1 }
            None => 0,
        }
    }
    #[no_mangle]
    pub unsafe extern "C" fn br_apply_force_at_point(w: *mut World, h: u64, f: *const f32, p: *const f32) {
        let (f, p) = (std::slice::from_raw_parts(f, 3), std::slice::from_raw_parts(p, 3));
        (&mut *w).apply_force_at_point(rb_from_u64(h), [f[0], f[1], f[2]], [p[0], p[1], p[2]]);
    }
    #[no_mangle]
    pub unsafe extern "C" fn br_apply_torque(w: *mut World, h: u64, t: *const f32) {
        let t = std::slice::from_raw_parts(t, 3);
        (&mut *w).apply_torque(rb_from_u64(h), [t[0], t[1], t[2]]);
    }

    #[no_mangle]
    pub unsafe extern "C" fn br_strike(w: *mut World, h: u64, impulse: *const f32, p: *const f32) {
        let (i, p) = (std::slice::from_raw_parts(impulse, 3), std::slice::from_raw_parts(p, 3));
        (&mut *w).strike(rb_from_u64(h), [i[0], i[1], i[2]], [p[0], p[1], p[2]]);
    }
    /// out3 = локальный якорь. Возвращает 1 при успехе.
    #[no_mangle]
    pub unsafe extern "C" fn br_grab_anchor(w: *const World, h: u64, world_point: *const f32, out3: *mut f32) -> i32 {
        let p = std::slice::from_raw_parts(world_point, 3);
        match (&*w).grab_anchor(rb_from_u64(h), [p[0], p[1], p[2]]) {
            Some(a) => { std::ptr::copy_nonoverlapping(a.as_ptr(), out3, 3); 1 }
            None => 0,
        }
    }
    #[no_mangle]
    pub unsafe extern "C" fn br_grab_pull(w: *mut World, h: u64, local_anchor: *const f32, target: *const f32, hertz: f32, max_accel: f32) {
        let (a, t) = (std::slice::from_raw_parts(local_anchor, 3), std::slice::from_raw_parts(target, 3));
        (&mut *w).grab_pull(rb_from_u64(h), [a[0], a[1], a[2]], [t[0], t[1], t[2]], hertz, max_accel);
    }
    #[no_mangle]
    pub unsafe extern "C" fn br_body_mass(w: *const World, h: u64) -> f32 { (&*w).mass(rb_from_u64(h)) }
    #[no_mangle]
    pub unsafe extern "C" fn br_body_sleeping(w: *const World, h: u64) -> i32 { (&*w).is_sleeping(rb_from_u64(h)) as i32 }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn slab() -> Vec<[i32; 3]> {
        let mut v = vec![];
        for x in 0..4 { for z in 0..4 { v.push([x, 0, z]); } }
        v
    }

    #[test]
    fn body_falls_and_rests_on_ground() {
        let mut w = World::new(0.0, -9.81, 0.0);
        w.add_static_box([-50.0, -1.0, -50.0], [50.0, 0.0, 50.0]);
        let b = w.add_voxel_body(&slab(), 0.5, [0.0, 10.0, 0.0]);
        for _ in 0..400 { w.step(1.0 / 20.0); }
        let s = w.get_state(b).unwrap();
        // плита 1 блок толщиной стоит на земле y=0 -> низ плиты около y=0, тело (начало) около 0
        assert!(s[1] > -0.05 && s[1] < 0.2, "y={}", s[1]);
        assert!(w.is_sleeping(b));
    }

    #[test]
    fn lift_force_beats_gravity() {
        let mut w = World::new(0.0, -9.81, 0.0);
        let b = w.add_voxel_body(&slab(), 0.5, [0.0, 10.0, 0.0]);
        let m = w.mass(b);
        for _ in 0..40 {
            let s = w.get_state(b).unwrap();
            // подъёмная сила = 1.5 * m * g в центре тела
            w.apply_force_at_point(b, [0.0, 1.5 * m * 9.81, 0.0], [s[0] + 2.0, s[1] + 0.5, s[2] + 2.0]);
            w.step(1.0 / 20.0);
        }
        let s = w.get_state(b).unwrap();
        assert!(s[1] > 11.0, "y={}", s[1]);
    }

    #[test]
    fn off_center_force_spins_body() {
        let mut w = World::new(0.0, 0.0, 0.0);
        let b = w.add_voxel_body(&slab(), 0.5, [0.0, 10.0, 0.0]);
        let m = w.mass(b);
        for _ in 0..20 {
            let s = w.get_state(b).unwrap();
            w.apply_force_at_point(b, [0.0, 3.0 * m, 0.0], [s[0] + 3.5, s[1] + 0.5, s[2] + 2.0]);
            w.step(1.0 / 20.0);
        }
        let s = w.get_state(b).unwrap();
        assert!(s[10].abs() + s[12].abs() > 0.1, "angvel={:?}", &s[10..13]);
    }

    #[test]
    fn hit_makes_block_physical_and_grab_moves_it() {
        // 1) блок лежит на земле как статика; «удар» превращает его в динамическое тело и толкает
        let mut w = World::new(0.0, -9.81, 0.0);
        w.add_static_box([-50.0, -1.0, -50.0], [50.0, 0.0, 50.0]);
        let b = w.add_voxel_body(&[[0, 0, 0]], 1.0, [5.0, 0.0, 5.0]);
        w.strike(b, [20.0, 8.0, 0.0], [5.5, 0.5, 5.5]);
        for _ in 0..10 { w.step(1.0 / 20.0); }
        let s = w.get_state(b).unwrap();
        assert!(s[0] > 5.5, "блок должен отлететь по x, x={}", s[0]);
        // 2) захват слизью: тянем блок в точку (0, 5, 0) и держим
        let anchor = w.grab_anchor(b, [s[0] + 0.5, s[1] + 0.5, s[2] + 0.5]).unwrap();
        for _ in 0..200 {
            w.grab_pull(b, anchor, [0.0, 5.0, 0.0], 4.0, 60.0);
            w.step(1.0 / 20.0);
        }
        let s = w.get_state(b).unwrap();
        let d = ((s[0] - 0.0).powi(2) + (s[1] - 5.0).powi(2) + (s[2] - 0.0).powi(2)).sqrt();
        assert!(d < 1.5, "блок должен висеть у цели, d={} pos={:?}", d, &s[0..3]);
    }
}
