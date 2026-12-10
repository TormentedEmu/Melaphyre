#include "Commands/Builtin/BuiltinCommands.h"

#include "Panels/Models/RectTransformModel.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIComponents.h"
#include "Melaphyre/UI/UIControls.h"
#include "Melaphyre/UI/UIFactory.h"
#include "Melaphyre/UI/UILayout.h"

#include <cmath>
#include <limits>
#include <string>
#include <vector>

// ui.*: standard UI elements and the RectTransform editing of the Inspector (Docs/Design/UI.md §12).
// Layout questions are answered at the Game view's resolution, the size the game's canvases are laid
// out at in the editor.

namespace Melaphyre {

	namespace {

		constexpr size_t MaxRectEntities = 1000;

		std::vector<std::string> KindNames()
		{
			std::vector<std::string> names;
			for (std::string_view name : UIFactory::GetKindNames())
				names.emplace_back(name);
			return names;
		}

		std::vector<std::string> PresetNames()
		{
			std::vector<std::string> names;
			for (std::string_view name : RectTransformModel::GetPresetNames())
				names.emplace_back(name);
			return names;
		}

		Json Vector(const glm::vec2& value)
		{
			return Json::array({ JsonUtils::Number(value.x), JsonUtils::Number(value.y) });
		}

		Json RectJson(const UIRect& rect)
		{
			const glm::vec2 size = rect.GetSize();
			return Json::array({ JsonUtils::Number(rect.Min.x), JsonUtils::Number(rect.Min.y), JsonUtils::Number(size.x), JsonUtils::Number(size.y) });
		}

		// A Vec2 parameter (the schema checked its shape); InvalidValue unless both numbers are finite.
		Expected<glm::vec2> ReadVec2(const Json& params, std::string_view key)
		{
			const Json& value = params[std::string(key)];
			const glm::vec2 vector(static_cast<float>(value[0].get<double>()), static_cast<float>(value[1].get<double>()));
			if (!std::isfinite(vector.x) || !std::isfinite(vector.y))
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{} must hold finite numbers", key)).WithData("field", key);
			return vector;
		}

		Expected<std::vector<Entity>> ResolveRectEntities(CommandContext& context, const Json& params)
		{
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			for (const Entity& entity : *entities)
			{
				if (!entity.HasComponent<RectTransformComponent>())
					return CommandError::Make(ErrorCode::ComponentMissing, fmt::format("'{}' has no RectTransform", entity.GetName()), "UI elements have a RectTransform; ui.create makes them.").WithData("entity", CommandContext::EntityInfo(entity));
			}
			return entities;
		}

		// The rect of the entity's parent at the Game view's resolution (empty outside every active canvas).
		UIRect ParentRect(CommandContext& context, Entity entity)
		{
			UILayout layout;
			layout.Resolve(context.GetScene(), context.GetEditor().GetGameViewSize());
			const UIElement* element = layout.Find(entity.GetHandle());
			if (!element || element->Parent < 0)
				return UIRect{ glm::vec2(0.0f), glm::vec2(0.0f) };
			return layout.GetElements()[static_cast<size_t>(element->Parent)].Rect;
		}

		// Writes a changed RectTransform the way component commands do: running systems hear about it.
		void StoreRect(Entity entity, const RectTransformComponent& rect)
		{
			entity.GetComponent<RectTransformComponent>() = rect;
			const ComponentInfo* info = ComponentRegistry::Find<RectTransformComponent>();
			MP_CORE_ASSERT(info, "RectTransform is not registered");
			entity.GetScene()->NotifyComponentChanged(entity, *info);
		}

		Json RectValues(Entity entity)
		{
			const RectTransformComponent& rect = entity.GetComponent<RectTransformComponent>();
			return Json{ { "entity", CommandContext::EntityInfo(entity) }, { "anchorMin", Vector(rect.AnchorMin) }, { "anchorMax", Vector(rect.AnchorMax) }, { "pivot", Vector(rect.Pivot) },
				{ "anchoredPosition", Vector(rect.AnchoredPosition) }, { "sizeDelta", Vector(rect.SizeDelta) } };
		}

		Schema RectsResult()
		{
			const Schema rect = Schema::Object()
									.Required("entity", Schema::Ref("EntityInfo"))
									.Required("anchorMin", Schema::Ref("Vec2"))
									.Required("anchorMax", Schema::Ref("Vec2"))
									.Required("pivot", Schema::Ref("Vec2"))
									.Required("anchoredPosition", Schema::Ref("Vec2"))
									.Required("sizeDelta", Schema::Ref("Vec2"));
			return Schema::Object().Required("rects", Schema::Array(rect)).Property("transient", Schema::Boolean());
		}

		Schema RectEntities()
		{
			return Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(MaxRectEntities);
		}

		// The canvas new elements go into when no parent was given: the scene's first canvas, or a new one.
		Entity FindOrCreateCanvas(CommandContext& context, bool& created)
		{
			Scene& scene = context.GetScene();
			const std::vector<entt::entity> canvases = UILayout::FindRootCanvases(scene);
			created = canvases.empty();
			if (!created)
				return Entity(canvases.front(), &scene);
			Entity canvas = UIFactory::Create(scene, UIElementKind::Canvas, Entity());
			context.MarkCreatedSubtree(canvas);
			return canvas;
		}

	}

	namespace BuiltinCommands {

		void RegisterUICommands(CommandRegistry& registry)
		{
			CommandBuilder(registry, "ui.create", "Create a UI element")
				.Summary("Creates a standard UI element (Canvas, Panel, Image, Text, Button, Toggle, Slider, ScrollView) with its children, styled with the built-in sprites.")
				.Description(
					"A Canvas fills the screen (1920 x 1080 reference resolution, scaled with the screen). Other elements go under `parent`, a canvas or a UI element (an entity with a RectTransform); "
					"without one, under the scene's first canvas, which is created when there is none (returned as `canvas`). Change the result with component.set and ui.setAnchors / ui.setRect.")
				.Params(Schema::Object()
						.Required("kind", Schema::Enum(KindNames()))
						.Property("parent", Schema::Ref("EntityRef"))
						.Property("name", Schema::String().MinLength(1).MaxLength(256).Description("Default: the kind's name."))
						.Property("text", Schema::String().MaxLength(65536).Description("Text, Button, Toggle: the label; \"\" for a Button or Toggle without one."))
						.Property("sprite", Schema::Ref("AssetRef").Description("Image, Button, Panel: a Sprite asset (its borders are kept on Buttons and Panels)."))
						.Property("texture", Schema::Ref("AssetRef").Description("Image, Button, Panel: a whole Texture2D, instead of a sprite."))
						.Property("minValue", Schema::Number().Default(0).Description("Slider."))
						.Property("maxValue", Schema::Number().Default(1).Description("Slider."))
						.Property("value", Schema::Number().Description("Slider: default minValue (clamped to the range)."))
						.Property("isOn", Schema::Boolean().Default(true).Description("Toggle."))
						.Property("sortOrder", Schema::Integer().Range(std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max()).Default(0).Description("Canvas: higher draws on top."))
						.Property("select", Schema::Boolean().Default(false)))
				.Result(Schema::Object()
						.Required("id", Schema::String())
						.Required("name", Schema::String())
						.Required("path", Schema::String())
						.Property("canvas", Schema::Ref("EntityInfo").Description("The canvas made for the element, when the scene had none."))
						.Property("transient", Schema::Boolean()))
				.Flags(CommandFlags::Undoable)
				.Errors({ ErrorCode::EntityNotFound, ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::InvalidValue })
				.Example("A Play button in the scene's canvas", Json::parse(R"({"kind":"Button","text":"Play","select":true})"))
				.Example("An icon button without a label", Json::parse(R"({"kind":"Button","text":"","texture":"Assets/UI/Pause.png"})"))
				.Example("A volume slider in a panel", Json::parse(R"({"kind":"Slider","parent":"/Canvas/Menu","name":"Volume","minValue":0,"maxValue":1,"value":0.8})"))
				.Handler([](CommandContext& context, const Json& params) -> CommandResult {
				Scene& scene = context.GetScene();
				const std::optional<UIElementKind> kind = UIFactory::ParseKind(context.GetString("kind"));
				if (!kind)
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' is not a UI element kind", context.GetString("kind")));

				UIElementOptions options;
				if (context.Has("name"))
				{
					options.Name = context.GetString("name");
					if (options.Name.find('/') != std::string::npos)
						return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' contains '/', which separates names in entity paths", options.Name)).WithData("field", "name");
				}
				if (context.Has("text"))
					options.Text = context.GetString("text");
				if (context.Has("sprite") && context.Has("texture"))
					return CommandError::Make(ErrorCode::InvalidValue, "Pass a sprite or a texture, not both").WithData("field", "texture");
				const bool takesPicture = *kind == UIElementKind::Image || *kind == UIElementKind::Button || *kind == UIElementKind::Panel;
				for (const char* key : { "sprite", "texture" })
				{
					if (!context.Has(key))
						continue;
					if (!takesPicture)
						return CommandError::Make(ErrorCode::InvalidValue, fmt::format("a {} has no {}", UIFactory::GetKindName(*kind), key), "Images, Buttons and Panels have one.").WithData("field", key);
					const bool isSprite = std::string_view(key) == "sprite";
					Expected<AssetHandle> picture = context.ResolveAsset(params[key], isSprite ? AssetType::Sprite : AssetType::Texture2D);
					if (!picture)
						return picture.GetError();
					(isSprite ? options.Sprite : options.Texture) = *picture;
				}
				options.MinValue = static_cast<float>(context.GetNumber("minValue"));
				options.MaxValue = static_cast<float>(context.GetNumber("maxValue"));
				if (!std::isfinite(options.MinValue) || !std::isfinite(options.MaxValue))
					return CommandError::Make(ErrorCode::InvalidValue, "minValue and maxValue must be finite numbers");
				SliderComponent range;
				range.MinValue = options.MinValue;
				range.MaxValue = options.MaxValue;
				options.Value = UIControls::ClampSliderValue(range, context.Has("value") ? static_cast<float>(context.GetNumber("value")) : options.MinValue);
				options.IsOn = context.GetBool("isOn");
				options.SortOrder = static_cast<int32_t>(context.GetInteger("sortOrder"));

				Entity parent;
				if (params.contains("parent"))
				{
					Expected<Entity> resolved = context.ResolveEntity(params["parent"]);
					if (!resolved)
						return resolved.GetError();
					parent = *resolved;
					if (Result<void> valid = UIFactory::CheckParent(*kind, parent); valid.IsError())
						return CommandError::Make(ErrorCode::InvalidValue, valid.GetError(), "Pass a canvas or a UI element as parent, or none to use the scene's first canvas.").WithData("field", "parent");
				}
				bool canvasCreated = false;
				Entity canvas;
				if (*kind != UIElementKind::Canvas && !parent)
				{
					canvas = FindOrCreateCanvas(context, canvasCreated);
					parent = canvas;
				}

				Entity element = UIFactory::Create(scene, *kind, parent, options);
				if (!element)
					return CommandError::Make(ErrorCode::InternalError, "The UI element could not be created");
				context.MarkCreatedSubtree(element);
				if (context.GetBool("select"))
					context.GetEditor().GetSelection().Set({ SelectionKind::Entities, { element.GetUUID() }, {}, element.GetUUID() });

				Json result = CommandContext::EntityInfo(element);
				if (canvasCreated)
					result["canvas"] = CommandContext::EntityInfo(canvas);
				return context.Finish(std::move(result));
			});

			CommandBuilder(registry, "ui.setAnchors", "Set UI anchors and pivots")
				.Summary("Changes the anchors and/or pivot of UI elements, keeping their rects where they are, or applies one of Unity's anchor presets.")
				.Description(
					"Presets: TopLeft ... BottomRight, the Stretch rows and columns and StretchAll (the Inspector's anchor grid). With a preset, `setPivot` also moves the pivot to the preset's point "
					"(Shift in the Inspector) and `setPosition` moves the element onto the anchors, stretched axes filling the parent (Alt). Otherwise `anchorMin`, `anchorMax` and `pivot` (fractions of the "
					"parent's rect, y down: [0, 0] is the top-left) are set; `axis` limits them to x (0) or y (1). `keepRect: false` sets them as they are. Rects are kept at the Game view's resolution.")
				.Params(Schema::Object()
						.Required("entities", RectEntities())
						.Property("preset", Schema::Enum(PresetNames()))
						.Property("setPivot", Schema::Boolean().Default(false))
						.Property("setPosition", Schema::Boolean().Default(false))
						.Property("anchorMin", Schema::Ref("Vec2"))
						.Property("anchorMax", Schema::Ref("Vec2"))
						.Property("pivot", Schema::Ref("Vec2"))
						.Property("axis", Schema::Integer().Range(0, 1).Description("Only this axis of anchorMin, anchorMax and pivot."))
						.Property("keepRect", Schema::Boolean().Default(true)))
				.Result(RectsResult())
				.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
				.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentMissing, ErrorCode::InvalidValue })
				.Example("Pin a health bar to the top-left corner", Json::parse(R"({"entities":["Health Bar"],"preset":"TopLeft","setPivot":true,"setPosition":true})"))
				.Example("Stretch a panel across the bottom", Json::parse(R"({"entities":["/Canvas/Bar"],"anchorMin":[0,1],"anchorMax":[1,1]})"))
				.Handler([](CommandContext& context, const Json& params) -> CommandResult {
				const bool hasPreset = params.contains("preset");
				const bool hasValues = params.contains("anchorMin") || params.contains("anchorMax") || params.contains("pivot");
				if (hasPreset == hasValues)
					return CommandError::Make(ErrorCode::InvalidValue, hasPreset ? "Pass a preset or anchor values, not both" : "Nothing to change", "Pass preset, or anchorMin / anchorMax / pivot.");
				std::optional<glm::vec2> anchorMin;
				std::optional<glm::vec2> anchorMax;
				std::optional<glm::vec2> pivot;
				const std::pair<std::string_view, std::optional<glm::vec2>*> vectors[] = { { "anchorMin", &anchorMin }, { "anchorMax", &anchorMax }, { "pivot", &pivot } };
				for (const auto& [key, target] : vectors)
				{
					if (!params.contains(std::string(key)))
						continue;
					Expected<glm::vec2> value = ReadVec2(params, key);
					if (!value)
						return value.GetError();
					*target = *value;
				}
				const std::optional<int64_t> axis = context.Has("axis") ? std::optional<int64_t>(context.GetInteger("axis")) : std::nullopt;
				Expected<std::vector<Entity>> entities = ResolveRectEntities(context, params);
				if (!entities)
					return entities.GetError();

				// Every value is checked before anything changes.
				std::vector<RectTransformComponent> changed;
				for (const Entity& entity : *entities)
				{
					RectTransformComponent rect = entity.GetComponent<RectTransformComponent>();
					const UIRect parent = ParentRect(context, entity);
					if (hasPreset)
					{
						const std::optional<AnchorPreset> preset = RectTransformModel::ParsePreset(context.GetString("preset"));
						RectTransformModel::ApplyPreset(rect, parent, *preset, context.GetBool("setPivot"), context.GetBool("setPosition"));
						changed.push_back(rect);
						continue;
					}
					// One axis or both of the given vectors, over the element's own values.
					auto merge = [&](const glm::vec2& current, const std::optional<glm::vec2>& given) {
						glm::vec2 result = current;
						for (int i = 0; i < 2; i++)
						{
							if (given && (!axis || *axis == i))
								result[i] = (*given)[i];
						}
						return result;
					};
					const glm::vec2 newMin = merge(rect.AnchorMin, anchorMin);
					const glm::vec2 newMax = merge(rect.AnchorMax, anchorMax);
					const glm::vec2 newPivot = merge(rect.Pivot, pivot);
					for (int i = 0; i < 2; i++)
					{
						if (newMin[i] > newMax[i])
							return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}': anchorMin would be past anchorMax on the {} axis", entity.GetName(), i == 0 ? "x" : "y")).WithData("entity", CommandContext::EntityInfo(entity));
					}
					if (context.GetBool("keepRect"))
					{
						RectLayout::SetPivotKeepingRect(rect, parent, newPivot);
						RectLayout::SetAnchorsKeepingRect(rect, parent, newMin, newMax);
					}
					else
					{
						rect.AnchorMin = newMin;
						rect.AnchorMax = newMax;
						rect.Pivot = newPivot;
					}
					changed.push_back(rect);
				}

				Json rects = Json::array();
				for (size_t index = 0; index < entities->size(); index++)
				{
					const Entity entity = (*entities)[index];
					context.Touch(entity);
					StoreRect(entity, changed[index]);
					rects.push_back(RectValues(entity));
				}
				return context.Finish(Json{ { "rects", std::move(rects) } });
			});

			CommandBuilder(registry, "ui.setRect", "Set UI positions, sizes and edges")
				.Summary("Moves and sizes UI elements with the Inspector's values: position, width and height, or the distances of the edges from the anchors.")
				.Description(
					"`x`/`y` set AnchoredPosition (the pivot's offset from the anchors, y down). `width`/`height` set the rect's size, growing about the pivot (on a stretched axis the size at the Game view's "
					"resolution). `left`, `top`, `right` and `bottom` move one edge to that distance from its anchor (positive inwards), as the Inspector shows for stretched axes. Applied in this order.")
				.Params(Schema::Object()
						.Required("entities", RectEntities())
						.Property("x", Schema::Number())
						.Property("y", Schema::Number())
						.Property("width", Schema::Number())
						.Property("height", Schema::Number())
						.Property("left", Schema::Number())
						.Property("top", Schema::Number())
						.Property("right", Schema::Number())
						.Property("bottom", Schema::Number()))
				.Result(RectsResult())
				.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
				.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentMissing, ErrorCode::InvalidValue })
				.Example("A 400 x 80 button 120 units below its anchor", Json::parse(R"({"entities":["Play Button"],"y":120,"width":400,"height":80})"))
				.Example("Inset a stretched panel by 24 units", Json::parse(R"({"entities":["/Canvas/Panel"],"left":24,"top":24,"right":24,"bottom":24})"))
				.Handler([](CommandContext& context, const Json& params) -> CommandResult {
				RectEdit edit;
				const std::pair<std::string_view, std::optional<float>*> values[] = { { "x", &edit.X }, { "y", &edit.Y }, { "width", &edit.Width }, { "height", &edit.Height },
					{ "left", &edit.Left }, { "top", &edit.Top }, { "right", &edit.Right }, { "bottom", &edit.Bottom } };
				bool any = false;
				for (const auto& [key, target] : values)
				{
					if (!context.Has(key))
						continue;
					const double value = context.GetNumber(key);
					if (!std::isfinite(value) || std::abs(value) > 1e7)
						return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{} must be a finite number of at most 10 million units", key)).WithData("field", key);
					*target = static_cast<float>(value);
					any = true;
				}
				if (!any)
					return CommandError::Make(ErrorCode::InvalidValue, "Nothing to change", "Pass x, y, width, height, left, top, right or bottom.");
				if ((edit.Width && *edit.Width < 0.0f) || (edit.Height && *edit.Height < 0.0f))
					return CommandError::Make(ErrorCode::InvalidValue, "width and height cannot be negative");
				Expected<std::vector<Entity>> entities = ResolveRectEntities(context, params);
				if (!entities)
					return entities.GetError();

				Json rects = Json::array();
				for (const Entity& entity : *entities)
				{
					RectTransformComponent rect = entity.GetComponent<RectTransformComponent>();
					RectTransformModel::ApplyEdit(rect, ParentRect(context, entity), edit);
					context.Touch(entity);
					StoreRect(entity, rect);
					rects.push_back(RectValues(entity));
				}
				return context.Finish(Json{ { "rects", std::move(rects) } });
			});

			CommandBuilder(registry, "ui.layout", "Get the UI layout")
				.Summary("Lays out the scene's canvases at the Game view's resolution (or a given size) and returns each canvas's scale and each element's screen rectangle.")
				.Description("Rectangles are [x, y, width, height] in screen pixels from the top-left (the bounding box of rotated elements). `visible` is false for elements clipped away by their masks. Inactive canvases and entities are not laid out.")
				.Params(Schema::Object()
						.Property("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000).Description("Default: every element."))
						.Property("width", Schema::Integer().Range(1, 16384).Description("Default: the Game view's width."))
						.Property("height", Schema::Integer().Range(1, 16384).Description("Default: the Game view's height.")))
				.Result(Schema::Object()
						.Required("screen", Schema::Ref("Vec2"))
						.Required("canvases", Schema::Array(Schema::Object().Required("entity", Schema::Ref("EntityInfo")).Required("sortOrder", Schema::Integer()).Required("scaleFactor", Schema::Number()).Required("size", Schema::Ref("Vec2"))))
						.Required("elements", Schema::Array(Schema::Object().Required("entity", Schema::Ref("EntityInfo")).Required("rect", Schema::Array(Schema::Number()).MinItems(4).MaxItems(4)).Required("visible", Schema::Boolean()).Required("drivenByLayoutGroup", Schema::Boolean())))
						.Property("missing", Schema::Array(Schema::Ref("EntityInfo")).Description("Requested entities that are not part of an active canvas.")))
				.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
				.Errors({ ErrorCode::EntityNotFound })
				.Example("Check a menu at 4K", Json::parse(R"({"width":3840,"height":2160})"))
				.Handler([](CommandContext& context, const Json& params) -> CommandResult {
				Scene& scene = context.GetScene();
				glm::uvec2 screen = context.GetEditor().GetGameViewSize();
				if (context.Has("width"))
					screen.x = static_cast<uint32_t>(context.GetInteger("width"));
				if (context.Has("height"))
					screen.y = static_cast<uint32_t>(context.GetInteger("height"));
				UILayout layout;
				layout.Resolve(scene, screen);

				Json canvases = Json::array();
				for (const UICanvas& canvas : layout.GetCanvases())
					canvases.push_back(Json{ { "entity", CommandContext::EntityInfo(Entity(canvas.Entity, &scene)) }, { "sortOrder", canvas.SortOrder }, { "scaleFactor", JsonUtils::Number(canvas.ScaleFactor) }, { "size", Vector(canvas.Size) } });

				auto describe = [&](const UIElement& element) {
					const UIRect bounds = layout.GetScreenBounds(element);
					const UIRect clipped = bounds.Intersect(element.Clip);
					const bool visible = clipped.Max.x > clipped.Min.x && clipped.Max.y > clipped.Min.y;
					return Json{ { "entity", CommandContext::EntityInfo(Entity(element.Entity, &scene)) }, { "rect", RectJson(bounds) }, { "visible", visible }, { "drivenByLayoutGroup", element.DrivenByLayoutGroup } };
				};
				Json elements = Json::array();
				Json missing = Json::array();
				if (params.contains("entities"))
				{
					Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
					if (!entities)
						return entities.GetError();
					for (const Entity& entity : *entities)
					{
						if (const UIElement* element = layout.Find(entity.GetHandle()))
							elements.push_back(describe(*element));
						else
							missing.push_back(CommandContext::EntityInfo(entity));
					}
				}
				else
				{
					for (const UIElement& element : layout.GetElements())
						elements.push_back(describe(element));
				}
				Json result = Json{ { "screen", Vector(glm::vec2(screen)) }, { "canvases", std::move(canvases) }, { "elements", std::move(elements) } };
				if (!missing.empty())
					result["missing"] = std::move(missing);
				return result;
			});
		}

	}

}
