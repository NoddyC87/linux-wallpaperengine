#pragma once

#include <vector>

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/Object.h"

namespace WallpaperEngine::Data::Model {
struct ObjectData;
}

namespace WallpaperEngine::Data::Parsers {
using JSON = WallpaperEngine::Data::JSON::JSON;
using namespace WallpaperEngine::Data::Model;

class ObjectParser {
public:
    static ObjectUniquePtr parse (const JSON& it, const Project& project);
    /** Reads the material of every mesh of a model layer, for the layer's skin (again after the meshes changed) */
    static void loadModelMaterials (const Project& project, ModelLayerData& data);
    /**
     * The side of a shape layer's square: the scene's projection height, before "scale". Scenes
     * without one (automatic, perspective) get 512, a guess.
     */
    [[nodiscard]] static int shapeSide (int sceneHeight) { return sceneHeight > 0 ? sceneHeight : 512; }

private:
    static std::vector<int> parseDependencies (const JSON& it);
    static SoundUniquePtr parseSound (const JSON& it, const Project& project, ObjectData base);
    static ImageUniquePtr
    parseImage (const JSON& it, const Project& project, ObjectData base, const std::string& image);
    static ImageUniquePtr parseImage (const JSON& it, const Project& project, ObjectData base, ModelUniquePtr model);
    static ObjectData parseBaseData (const JSON& it, const Project& project);
    /** A camera layer's own paths, from the file its \"path\" names */
    static std::vector<CameraLayerPath> parseCameraLayerPaths (const JSON& it, const Project& project);
    /** Null when the model cannot be drawn: the layer is then a plain group */
    static ObjectUniquePtr parseModelLayer (const JSON& it, const Project& project, ObjectData& base);
    static ParticleUniquePtr parseParticle (const JSON& it, const Project& project, ObjectData base);
    static TextUniquePtr parseText (const JSON& it, const Project& project, ObjectData base);
    static std::vector<ImageEffectUniquePtr> parseEffects (const JSON& it, const Project& project);
    static ImageEffectUniquePtr parseEffect (const JSON& it, const Project& project);
    static std::vector<ImageEffectPassOverrideUniquePtr>
    parseEffectPassOverrides (const JSON& it, const Project& project);
    static ImageEffectPassOverrideUniquePtr parseEffectPass (const JSON& it, const Project& project);
    static ComboMap parseComboMap (const JSON& it);
    static std::vector<ImageAnimationLayerUniquePtr> parseAnimationLayers (const JSON& it, const Project& project);
    static ImageAnimationLayerUniquePtr parseAnimationLayer (const JSON& it, const Project& project);

    // Particle parsing helpers
    static ParticleEmitter parseParticleEmitter (const JSON& it, bool pixel);
    static ParticleInitializerUniquePtr
    parseParticleInitializer (const JSON& it, const Properties& properties, bool pixel);
    static ParticleOperatorUniquePtr parseParticleOperator (const JSON& it, const Properties& properties, bool pixel);
    static ParticleRenderer parseParticleRenderer (const JSON& it);
    static ParticleControlPoint parseParticleControlPoint (const JSON& it);
    static ParticleChild parseParticleChild (const JSON& it, const Project& project, int parentId);
    static ParticleInstanceOverride parseParticleInstanceOverride (const JSON& it, const Properties& properties);
};
} // namespace WallpaperEngine::Data::Parsers
