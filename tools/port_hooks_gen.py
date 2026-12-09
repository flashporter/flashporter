"""The generated defaults of the PortHooks_* the platform asks (port_hooks.h), from port.json "hooks":

  "hooks": {
    "state":      {"class": "FlxG", "member": "state", "game": "_game"},
    "camera":     {"class": "FlxG", "member": "camera"},
    "mouse":      {"class": "FlxG", "member": "mouse"},
    "stageWidth": {"class": "FlxG", "member": "width"},
    "score":      {"class": "FlxG", "member": "score"}
  }

The framework's names are the game's configuration; the engine names no framework class.
tools/port.py appends extra() to generated/game/gen/PortHooks.c.
"""


def _getter(fn, hook, rtype, comment, fallback):
    """a hook that reads one member of a class looked up by name, once; rtype Any or Number"""
    if not hook:
        return "\n%s %s(void)\n{\n\treturn %s; /* not configured (port.json \"hooks\") */\n}\n" % (rtype, fn, fallback)
    klass, member = hook["class"], hook["member"]
    body = """
%s %s(void)
{
	static const As3Class *klass;
	static bool looked, has;
	if (!looked) {
		looked = true;
		klass = as3_class_named("%s");
		has = klass != NULL && dyn_has(any_class(klass), any_str("%s"));
	}
""" % (rtype, fn, klass, member)
    if rtype == "Any":
        body += "\treturn has ? dyn_get(any_class(klass), \"%s\") : ANY_NULL;\n}\n" % member
    else:
        body += ("\tAny v = has ? dyn_get(any_class(klass), \"%s\") : ANY_UNDEF;\n"
                 "\treturn v.tag == ANY_T_NUM ? v.u.n : %s;\n}\n" % (member, fallback))
    return "\n/* %s */" % comment + body


def extra(hooks):
    """the C of the hooks that are not PortHooks_state (port.py writes it after its own)"""
    h = hooks or {}
    return (_getter("PortHooks_camera", h.get("camera"), "Any",
                    "the game's camera (focus window, button places): port.json \"hooks\"", "ANY_NULL")
            + _getter("PortHooks_mouse", h.get("mouse"), "Any",
                      "the game's mouse object (the cursor picture): port.json \"hooks\"", "ANY_NULL")
            + _getter("PortHooks_stageWidth", h.get("stageWidth"), "Number",
                      "the game's stage width in its own pixels (a button's place): 0 = unknown", "0")
            + _getter("PortHooks_score", h.get("score"), "Number",
                      "the score written in trace.csv: port.json \"hooks\"", "0"))
