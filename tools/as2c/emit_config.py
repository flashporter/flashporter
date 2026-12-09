"""CONFIG:: compile constants (mxmlc): from port.json "config" (World.config), false when undefined."""
from emit_base import E, cstr


class EmitConfig:
    def s_ConfigBlock(self, n, ind):
        v = self.w.config.get(n.name, "false")
        if v in ("false", "", "0", "NaN"):
            return []
        return self.block_lines(n.body, ind)

    def x_Config(self, n):
        v = self.w.config.get(n.name, "false")
        if v in ("true", "false"):
            return E(v, "Boolean", "bool")
        try:
            float(v)
            return E(v, "Number")
        except ValueError:
            return E(cstr(v), "String")
