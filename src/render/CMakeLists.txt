add_library(openbl_render
    character_renderer.cpp
    detail_prop_renderer.cpp
    glass_debris_renderer.cpp
    glass_scene.cpp
    god_light.cpp
    light_shafts.cpp
    rain_renderer.cpp
    lamp_streaks.cpp
    wet_reflections.cpp
    baked_props.cpp
    lamp_shadows.cpp
    light_styles.cpp
    fire_lights.cpp
    map_materials.cpp
    material_system.cpp
    particle_renderer.cpp
    fire_air.cpp
    fire_sparks.cpp
    prop_lighting.cpp
    prop_renderer.cpp
    beam_renderer.cpp
    rope_renderer.cpp
    screen_feedback.cpp
    ambient_occlusion.cpp
    openness.cpp
    bloom.cpp
    shard_renderer.cpp
    water_sight.cpp
    water_sight_renderer.cpp
    footstep_renderer.cpp
    sky_renderer.cpp
    sprite_renderer.cpp
    surface_grain.cpp
    texture_upload.cpp
    ui_renderer.cpp
    world_renderer.cpp)
add_library(openbl::render ALIAS openbl_render)

target_include_directories(openbl_render PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(openbl_render PUBLIC openbl::formats openbl::vfs openbl::anim openbl::particles openbl::rhi PRIVATE openbl::core openbl_options openbl_glm)

openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/world.hlsl vert vs_main openbl_world_vs ${PROJECT_SOURCE_DIR}/shaders/light_walls.hlsli ${PROJECT_SOURCE_DIR}/shaders/fire_light.hlsli ${PROJECT_SOURCE_DIR}/shaders/six_views.hlsli ${PROJECT_SOURCE_DIR}/shaders/flash_shadow.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/world.hlsl frag ps_main openbl_world_ps ${PROJECT_SOURCE_DIR}/shaders/light_walls.hlsli ${PROJECT_SOURCE_DIR}/shaders/fire_light.hlsli ${PROJECT_SOURCE_DIR}/shaders/six_views.hlsli ${PROJECT_SOURCE_DIR}/shaders/flash_shadow.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/glass_debris.hlsl vert vs_main openbl_glass_debris_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/glass_debris.hlsl frag ps_main openbl_glass_debris_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/glass.hlsl frag ps_glass openbl_glass_ps ${PROJECT_SOURCE_DIR}/shaders/world.hlsl ${PROJECT_SOURCE_DIR}/shaders/light_walls.hlsli ${PROJECT_SOURCE_DIR}/shaders/fire_light.hlsli ${PROJECT_SOURCE_DIR}/shaders/six_views.hlsli ${PROJECT_SOURCE_DIR}/shaders/flash_shadow.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/detail.hlsl vert vs_main openbl_detail_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/detail.hlsl frag ps_main openbl_detail_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/prop.hlsl vert vs_main openbl_prop_vs ${PROJECT_SOURCE_DIR}/shaders/lamp_receive.hlsli ${PROJECT_SOURCE_DIR}/shaders/light_walls.hlsli ${PROJECT_SOURCE_DIR}/shaders/fire_light.hlsli ${PROJECT_SOURCE_DIR}/shaders/six_views.hlsli ${PROJECT_SOURCE_DIR}/shaders/flash_shadow.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/prop.hlsl frag ps_main openbl_prop_ps ${PROJECT_SOURCE_DIR}/shaders/lamp_receive.hlsli ${PROJECT_SOURCE_DIR}/shaders/light_walls.hlsli ${PROJECT_SOURCE_DIR}/shaders/fire_light.hlsli ${PROJECT_SOURCE_DIR}/shaders/six_views.hlsli ${PROJECT_SOURCE_DIR}/shaders/flash_shadow.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/textured.hlsl vert vs_main openbl_textured_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/textured.hlsl frag ps_main openbl_textured_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/sky.hlsl vert vs_main openbl_sky_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/sky.hlsl frag ps_main openbl_sky_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/water.hlsl vert vs_main openbl_water_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/water.hlsl frag ps_main openbl_water_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/skinned.hlsl vert vs_main openbl_skinned_vs ${PROJECT_SOURCE_DIR}/shaders/lamp_receive.hlsli ${PROJECT_SOURCE_DIR}/shaders/six_views.hlsli ${PROJECT_SOURCE_DIR}/shaders/flash_shadow.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/skinned.hlsl frag ps_main openbl_skinned_ps ${PROJECT_SOURCE_DIR}/shaders/lamp_receive.hlsli ${PROJECT_SOURCE_DIR}/shaders/six_views.hlsli ${PROJECT_SOURCE_DIR}/shaders/flash_shadow.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/skinned.hlsl frag ps_lod openbl_skinned_lod_ps ${PROJECT_SOURCE_DIR}/shaders/lamp_receive.hlsli ${PROJECT_SOURCE_DIR}/shaders/six_views.hlsli ${PROJECT_SOURCE_DIR}/shaders/flash_shadow.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/shadow.hlsl vert vs_main openbl_shadow_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/shadow.hlsl vert vs_skinned openbl_shadow_skinned_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/shadow.hlsl vert vs_model openbl_shadow_model_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/shadow.hlsl frag ps_main openbl_shadow_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/particle.hlsl vert vs_main openbl_particle_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/particle.hlsl frag ps_main openbl_particle_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/particle_soft.hlsl vert vs_soft openbl_particle_soft_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/particle_soft.hlsl frag ps_soft openbl_particle_soft_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/particle_refract.hlsl frag ps_refract openbl_particle_refract_ps
                  ${PROJECT_SOURCE_DIR}/shaders/particle.hlsl)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/fire_air.hlsl vert vs_smoke openbl_fire_air_smoke_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/fire_air.hlsl frag ps_smoke openbl_fire_air_smoke_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/fire_air.hlsl vert vs_spark openbl_fire_air_spark_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/fire_air.hlsl frag ps_spark openbl_fire_air_spark_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/beam.hlsl vert vs_main openbl_beam_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/beam.hlsl frag ps_main openbl_beam_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/shard.hlsl vert vs_main openbl_shard_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/shard.hlsl frag ps_main openbl_shard_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/water_sight.hlsl vert vs_main openbl_water_sight_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/water_sight.hlsl frag ps_main openbl_water_sight_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/footstep.hlsl vert vs_main openbl_footstep_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/footstep.hlsl frag ps_main openbl_footstep_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/rope.hlsl vert vs_main openbl_rope_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/rope.hlsl frag ps_main openbl_rope_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/sprite.hlsl vert vs_main openbl_sprite_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/sprite.hlsl frag ps_main openbl_sprite_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/sprite.hlsl vert vs_soft openbl_sprite_soft_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/sprite.hlsl frag ps_soft openbl_sprite_soft_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/celerity_trails.hlsl vert vs_main openbl_celerity_trails_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/celerity_trails.hlsl frag ps_main openbl_celerity_trails_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/feedback.hlsl vert vs_main openbl_feedback_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/feedback.hlsl frag ps_main openbl_feedback_ps ${PROJECT_SOURCE_DIR}/shaders/tone.hlsli ${PROJECT_SOURCE_DIR}/shaders/output.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/ambient_occlusion.hlsl vert vs_main openbl_ambient_occlusion_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/ambient_occlusion.hlsl frag ps_main openbl_ambient_occlusion_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/bloom.hlsl vert vs_main openbl_bloom_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/light_shafts.hlsl vert vs_main openbl_light_shafts_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/light_shafts.hlsl frag ps_source openbl_light_shafts_source_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/light_shafts.hlsl frag ps_rows openbl_light_shafts_rows_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/light_shafts.hlsl frag ps_centre openbl_light_shafts_centre_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/light_shafts.hlsl frag ps_march openbl_light_shafts_march_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/light_shafts.hlsl frag ps_composite openbl_light_shafts_composite_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/rain.hlsl vert vs_drop openbl_rain_drop_vs ${PROJECT_SOURCE_DIR}/shaders/rain_cover.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/rain.hlsl frag ps_drop openbl_rain_drop_ps ${PROJECT_SOURCE_DIR}/shaders/rain_cover.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/rain.hlsl vert vs_splash openbl_rain_splash_vs ${PROJECT_SOURCE_DIR}/shaders/rain_cover.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/rain.hlsl frag ps_splash openbl_rain_splash_ps ${PROJECT_SOURCE_DIR}/shaders/rain_cover.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/rain.hlsl vert vs_curtain openbl_rain_curtain_vs ${PROJECT_SOURCE_DIR}/shaders/rain_cover.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/rain.hlsl frag ps_curtain openbl_rain_curtain_ps ${PROJECT_SOURCE_DIR}/shaders/rain_cover.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/rain.hlsl vert vs_flash openbl_rain_flash_vs ${PROJECT_SOURCE_DIR}/shaders/rain_cover.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/rain.hlsl frag ps_flash openbl_rain_flash_ps ${PROJECT_SOURCE_DIR}/shaders/rain_cover.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/wet_reflections.hlsl vert vs_main openbl_wet_reflections_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/wet_reflections.hlsl frag ps_march openbl_wet_reflections_march_ps
                  ${PROJECT_SOURCE_DIR}/shaders/rain_cover.hlsli ${PROJECT_SOURCE_DIR}/shaders/light_walls.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/wet_reflections.hlsl frag ps_apply openbl_wet_reflections_apply_ps
                  ${PROJECT_SOURCE_DIR}/shaders/rain_cover.hlsli ${PROJECT_SOURCE_DIR}/shaders/light_walls.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/wet_reflections.hlsl frag ps_streaks openbl_wet_reflections_streaks_ps
                  ${PROJECT_SOURCE_DIR}/shaders/rain_cover.hlsli ${PROJECT_SOURCE_DIR}/shaders/light_walls.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/floor_gloss.hlsl vert vs_main openbl_floor_gloss_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/floor_gloss.hlsl frag ps_main openbl_floor_gloss_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/lamp_shadow.hlsl vert vs_main openbl_lamp_shadow_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/lamp_shadow.hlsl frag ps_main openbl_lamp_shadow_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/lamp_shadow.hlsl vert vs_cutout openbl_lamp_shadow_cut_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/lamp_shadow.hlsl frag ps_cutout openbl_lamp_shadow_cut_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/god_light.hlsl vert vs_main openbl_god_light_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/god_light.hlsl frag ps_main openbl_god_light_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/bloom.hlsl frag ps_main openbl_bloom_ps)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/present.hlsl vert vs_main openbl_present_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/present.hlsl frag ps_main openbl_present_ps ${PROJECT_SOURCE_DIR}/shaders/tone.hlsli ${PROJECT_SOURCE_DIR}/shaders/output.hlsli)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/ui.hlsl vert vs_main openbl_ui_vs)
openbl_add_shader(openbl_render ${PROJECT_SOURCE_DIR}/shaders/ui.hlsl frag ps_main openbl_ui_ps)
