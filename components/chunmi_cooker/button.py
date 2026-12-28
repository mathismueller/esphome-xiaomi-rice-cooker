import esphome.codegen as cg
from esphome.components import button
import esphome.config_validation as cv
from . import chunmi_cooker_ns, ChunmiCooker, CONF_CHUNMI_COOKER_ID

CookerButton = chunmi_cooker_ns.class_("CookerButton", button.Button)
CookerButtonAction = chunmi_cooker_ns.enum("CookerButtonAction", is_class=True)

CONF_CANCEL = "cancel"
CONF_ACKNOWLEDGE = "acknowledge"
CONF_MUTE = "mute"
CONF_REFRESH = "refresh"

CONF_START_STANDARD_RICE = "start_standard_rice"
CONF_START_QUICK_RICE = "start_quick_rice"
CONF_START_PORRIDGE = "start_porridge"
CONF_START_KEEP_WARM = "start_keep_warm"
CONF_START_COOKING = "start_cooking"
CONF_START_CAKE = "start_cake"
CONF_START_YOGHURT = "start_yoghurt"
CONF_START_SUSHI_RICE = "start_sushi_rice"
CONF_START_EXPRESS_RICE = "start_express_rice"
CONF_START_HOTPOT = "start_hotpot"
CONF_START_SOUS_VIDE = "start_sous_vide"
CONF_START_CHOCOLATE_MELT = "start_chocolate_melt"
CONF_START_CHOCOLATE_TEMPER = "start_chocolate_temper"
CONF_START_SELECTED_MENU = "start_selected_menu"
CONF_START_FAVORITE = "start_favorite"
CONF_SET_SELECTED_AS_FAVORITE = "set_selected_as_favorite"

BUTTON_ACTIONS = {
    CONF_CANCEL: (CookerButtonAction.CANCEL, "mdi:cancel"),
    CONF_ACKNOWLEDGE: (CookerButtonAction.ACKNOWLEDGE, "mdi:bell-cancel-outline"),
    CONF_MUTE: (CookerButtonAction.MUTE, "mdi:volume-off"),
    CONF_REFRESH: (CookerButtonAction.REFRESH, "mdi:refresh"),
    CONF_START_SELECTED_MENU: (CookerButtonAction.START_SELECTED_MENU, "mdi:play"),
    CONF_START_STANDARD_RICE: (CookerButtonAction.START_STANDARD_RICE, "mdi:rice"),
    CONF_START_QUICK_RICE: (CookerButtonAction.START_QUICK_RICE, "mdi:clock-fast"),
    CONF_START_PORRIDGE: (CookerButtonAction.START_PORRIDGE, "mdi:bowl-mix"),
    CONF_START_KEEP_WARM: (CookerButtonAction.START_KEEP_WARM, "mdi:heat-wave"),
    CONF_START_COOKING: (CookerButtonAction.START_COOKING, "mdi:pot-steam"),
    CONF_START_CAKE: (CookerButtonAction.START_CAKE, "mdi:cake-variant"),
    CONF_START_YOGHURT: (CookerButtonAction.START_YOGHURT, "mdi:cup"),
    CONF_START_SUSHI_RICE: (CookerButtonAction.START_SUSHI_RICE, "mdi:rice"),
    CONF_START_EXPRESS_RICE: (CookerButtonAction.START_EXPRESS_RICE, "mdi:flash-outline"),
    CONF_START_HOTPOT: (CookerButtonAction.START_HOTPOT, "mdi:pot-mix"),
    CONF_START_SOUS_VIDE: (CookerButtonAction.START_SOUS_VIDE, "mdi:thermometer-water"),
    CONF_START_CHOCOLATE_MELT: (CookerButtonAction.START_CHOCOLATE_MELT, "mdi:pot-steam-outline"),
    CONF_START_CHOCOLATE_TEMPER: (CookerButtonAction.START_CHOCOLATE_TEMPER, "mdi:thermometer-low"),
    CONF_START_FAVORITE: (CookerButtonAction.START_FAVORITE, "mdi:star-play"),
    CONF_SET_SELECTED_AS_FAVORITE: (CookerButtonAction.SET_SELECTED_AS_FAVORITE, "mdi:star-plus"),
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_CHUNMI_COOKER_ID): cv.use_id(ChunmiCooker),
        **{
            cv.Optional(key): button.button_schema(CookerButton, icon=icon)
            for key, (_, icon) in BUTTON_ACTIONS.items()
        },
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_CHUNMI_COOKER_ID])
    for conf_key, (action, _) in BUTTON_ACTIONS.items():
        if conf_key in config:
            b = await button.new_button(config[conf_key], action)
            cg.add(b.set_parent(hub))
