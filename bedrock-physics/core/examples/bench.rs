use bedrock_rigid::World;
use std::time::Instant;
fn main() {
    let mut w = World::new(0.0, -9.81, 0.0);
    w.add_static_box([-200.0, -1.0, -200.0], [200.0, 0.0, 200.0]);
    // 40 тел (по ~"танк": 6x2x4=48 блоков) падают на землю и сталкиваются
    let mut cells = vec![];
    for x in 0..6 { for y in 0..2 { for z in 0..4 { cells.push([x, y, z]); } } }
    let bodies: Vec<_> = (0..40).map(|i| w.add_voxel_body(&cells, 0.6, [(i % 8) as f32 * 7.0, 5.0 + (i / 8) as f32 * 4.0, 0.0])).collect();
    let steps = 600; let t = Instant::now(); let mut worst = 0.0f64;
    for _ in 0..steps { let s = Instant::now(); w.step(1.0/20.0); worst = worst.max(s.elapsed().as_secs_f64()*1000.0); }
    let avg = t.elapsed().as_secs_f64()*1000.0 / steps as f64;
    let asleep = bodies.iter().filter(|b| w.is_sleeping(**b)).count();
    println!("40 тел x 48 блоков: avg {:.3} мс/шаг, worst {:.3} мс, спят {}/40", avg, worst, asleep);
}
