"""B01 lighting studies. Run in the editor Python console during L_BossMeadow PIE only."""
import unreal as u


def preview(time_of_day):
    # Never change the editor world or the saved morning lighting.
    world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_game_world()
    game = u.GameplayStatics
    if not world or game.get_current_level_name(world) != "L_BossMeadow":
        raise RuntimeError("Start L_BossMeadow PIE first")
    pitch, yaw, power, temperature, moon_power, sky_power, fog_density, bias, wind = {
        "sunset": (-4, 135, 3.0, 3000, 0.0, 0.65, 0.035, -0.3, 1.2),
        "night": (20, 155, 0.0, 3000, 0.45, 0.18, 0.025, -1.0, 1.5),
    }[time_of_day]

    def one(cls):
        actor, = game.get_all_actors_of_class(world, cls)
        return actor

    # Atmosphere and clouds follow the two atmosphere light indices saved on the map.
    one(u.SkyAtmosphere)
    one(u.VolumetricCloud)
    lights = game.get_all_actors_of_class(world, u.DirectionalLight)
    sun, = [actor for actor in lights if actor.actor_has_tag("MeadowSun")]
    moon, = [actor for actor in lights if actor.actor_has_tag("MeadowMoon")]
    sun.set_actor_rotation(u.Rotator(pitch=pitch, yaw=yaw, roll=0), False)
    moon.set_actor_rotation(u.Rotator(pitch=-29 if moon_power else -4, yaw=yaw-180, roll=0), False)
    sunlight = sun.get_component_by_class(u.DirectionalLightComponent)
    moonlight = moon.get_component_by_class(u.DirectionalLightComponent)
    sunlight.set_temperature(temperature)
    sunlight.set_intensity(power)
    moonlight.set_intensity(moon_power)
    # Manual PIE studies bypass the HP-driven lighting director.
    lighting = u.load_asset("/Game/Materials/MPC_MeadowLighting")
    u.MaterialLibrary.set_scalar_parameter_value(world, lighting, "RampPhase", 2 if moon_power else 1)
    for name, actor, weight in (("SunDir", sun, power), ("MoonDir", moon, moon_power),
                                ("KeyDir", moon if moon_power else sun, 1)):
        ray = actor.get_actor_forward_vector()
        u.MaterialLibrary.set_vector_parameter_value(world, lighting, name, u.LinearColor(-ray.x, -ray.y, -ray.z, weight))
    for grid in u.ObjectIterator(u.RTPSVegetationGridSubsystem):
        if grid.get_outer() == world:
            grid.set_meadow_leaf_lighting(u.MaterialLibrary.get_vector_parameter_value(world, lighting, "KeyDir"),
                                          2 if moon_power else 1)
    sky = one(u.SkyLight).get_component_by_class(u.SkyLightComponent)
    sky.set_intensity(sky_power)
    fog = one(u.ExponentialHeightFog).get_component_by_class(u.ExponentialHeightFogComponent)
    fog.set_fog_density(fog_density)
    volume = one(u.PostProcessVolume)
    settings = volume.get_editor_property("settings")
    settings.set_editor_property("override_auto_exposure_bias", True)
    settings.set_editor_property("auto_exposure_bias", bias)
    volume.set_editor_property("settings", settings)
    mpc = u.load_asset("/Game/Materials/MPC_Wind")
    u.MaterialLibrary.set_scalar_parameter_value(world, mpc, "WindStrength", wind)
    return dict(sun=sunlight.get_editor_property("intensity"),
                moon=moonlight.get_editor_property("intensity"),
                sky=sky.get_editor_property("intensity"), fog=fog.get_editor_property("fog_density"),
                exposure=volume.get_editor_property("settings").get_editor_property("auto_exposure_bias"),
                wind=u.MaterialLibrary.get_scalar_parameter_value(world, mpc, "WindStrength"))
