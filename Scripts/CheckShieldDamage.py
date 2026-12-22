"""Run from the Python console during standalone Play In Editor or UnrealEditor -game."""
import math
import unreal


def load_effect(name):
    return unreal.load_class(None, f"/Game/ProjectSneak/Blueprints/Effects/{name}.{name}_C")


def tag(name):
    value = unreal.GameplayTag()
    value.import_text(f'(TagName="{name}")')
    return value


def apply_effect(asc, effect_class, magnitude_tag, magnitude):
    spec = asc.make_outgoing_spec(effect_class, 1.0, asc.make_effect_context())
    unreal.AbilitySystemLibrary.assign_tag_set_by_caller_magnitude(spec, magnitude_tag, magnitude)
    return asc.apply_gameplay_effect_spec_to_self(spec)


def spawn_test_pawn(world_context):
    transform = unreal.Transform(location=unreal.Vector(0, 0, -100000))
    statics = unreal.get_default_object(unreal.GameplayStatics)
    scale = unreal.SpawnActorScaleMethod.MULTIPLY_WITH_ROOT
    pawn = statics.call_method("BeginDeferredActorSpawnFromClass", (
        world_context, unreal.ProjectSneakCharacter, transform,
        unreal.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN, None, scale))
    return statics.call_method("FinishSpawningActor", (pawn, transform, scale))


def run():
    shield_effect = load_effect("GE_Shield")
    damage_effect = load_effect("GE_DamageShield")
    shield_tag, damage_tag = tag("Data.Shield"), tag("Data.Damage")
    shield_attribute = unreal.GameplayAttribute()
    shield_attribute.import_text('(AttributeName="Shield",Attribute=/Script/ProjectSneak.SharedAttributeSet:Shield,AttributeOwner="/Script/CoreUObject.Class\'/Script/ProjectSneak.SharedAttributeSet\'")')
    player = next((pc for pc in unreal.ObjectIterator(unreal.PlayerController)
                   if isinstance(pc.get_outer(), unreal.Level) and pc.is_local_controller() and pc.has_authority()), None)
    assert player, "Start a standalone game or a listen-server Play In Editor session first"
    failures = []
    cases = [
        ("two grants, partial hit", [3, 3], 2, 0, 4, []),
        ("last shield overflows", [1], 3, 0, 0, [-2]),
        ("exact break", [3], 3, 0, 0, []),
        ("unshielded", [], 3, 0, 0, [-3]),
        ("stacked overkill", [3, 3], 8, 0, 0, [-2]),
        ("regrant after partial hit", [3], 2, 3, 4, []),
        ("refresh at authored stack cap", [3, 3], 2, 3, 4, []),
    ]
    for label, grants, hit, regrant, expected_shield, expected_health_events in cases:
        pawn = spawn_test_pawn(player)
        try:
            asc = pawn.get_component_by_class(unreal.AbilitySystemComponent)
            attributes = pawn.get_editor_property("shared_attribute_set")
            health_events = []
            attributes.on_health_damaged.add_callable(health_events.append)
            for amount in grants:
                apply_effect(asc, shield_effect, shield_tag, amount)
            before, found = unreal.AbilitySystemLibrary.get_float_attribute(pawn, shield_attribute)
            assert found and math.isclose(before, sum(grants)), f"{label}: shield grants produced {before}"
            apply_effect(asc, damage_effect, damage_tag, -hit)
            if regrant:
                apply_effect(asc, shield_effect, shield_tag, regrant)
            after, found = unreal.AbilitySystemLibrary.get_float_attribute(pawn, shield_attribute)
            unreal.log(f"ShieldDamage {label}: shield={after}, health damage events={health_events}")
            if not found or not math.isclose(after, expected_shield) or health_events != expected_health_events:
                failures.append(label)
        finally:
            pawn.destroy_actor()
    assert not failures, f"Shield damage regressions: {failures}"
    unreal.log(f"Passed all {len(cases)} shield damage cases")


run()
