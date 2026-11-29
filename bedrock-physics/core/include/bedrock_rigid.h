// C-API ядра твёрдых тел (bedrock_rigid). Handles — непрозрачные u64. Единицы: метры, секунды, кг; 1 блок = 1 м.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct BrWorld BrWorld;
BrWorld* br_world_create(float gx, float gy, float gz);
void     br_world_destroy(BrWorld*);
void     br_world_step(BrWorld*, float dt);                       // вызывать с фикс. dt (напр. 1/20 или подшаги)
uint64_t br_add_static_box(BrWorld*, const float min[3], const float max[3]);
void     br_remove_static(BrWorld*, uint64_t collider);
uint64_t br_add_voxel_body(BrWorld*, const int32_t* cells_xyz, uint32_t count, float density, const float pos[3]);
void     br_remove_body(BrWorld*, uint64_t body);
int32_t  br_get_state(const BrWorld*, uint64_t body, float out13[13]); // pos3, quat xyzw, linvel3, angvel3
void     br_apply_force_at_point(BrWorld*, uint64_t body, const float f[3], const float world_point[3]);
void     br_apply_torque(BrWorld*, uint64_t body, const float t[3]);
void     br_strike(BrWorld*, uint64_t body, const float impulse[3], const float world_point[3]);   // удар палкой
int32_t  br_grab_anchor(const BrWorld*, uint64_t body, const float world_point[3], float out_local3[3]); // захват слизью: старт
void     br_grab_pull(BrWorld*, uint64_t body, const float local_anchor[3], const float target[3], float hertz, float max_accel); // каждый тик
float    br_body_mass(const BrWorld*, uint64_t body);
int32_t  br_body_sleeping(const BrWorld*, uint64_t body);
#ifdef __cplusplus
}
#endif
