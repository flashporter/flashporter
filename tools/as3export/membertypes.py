"""The types of the members of a SWF's own classes: what `o.name`, `o.name(..)` and `C.name` give.

The bytecode has the type of every field, getter and method, but a register has none unless the compiler wrote a coerce.
A compiler that writes small getters in place (ASC 2.0 -inline) writes none for its copies: `(_loc10_ = _loc8_).mFilter`.
Written as `var _loc10_:*`, each such read is a name looked up at run time, slow, and a private field is not found at all
(Samorost 1, 2026-12-22). body.py asks this table when it gives a value its type.

Types are the names' texts (as3names.Names.ref), the same as everywhere in body.py. A class of Flash itself is not here:
its members have no known type (None).
"""

SLOT, METHOD, GETTER, SETTER, CLASS, FUNCTION, CONST = range(7)


class MemberTypes:
    def __init__(self, abc, names):
        """names: a Names of this ABC, asked without recording imports"""
        self.abc, self.names = abc, names
        self.classes = {}      # the class's text -> (instance, class), None for two classes of one text
        for inst, cls in zip(abc.instances, abc.classes):
            text = names.ref(inst.name, record=False)
            self.classes[text] = None if text in self.classes else (inst, cls)

    def is_class(self, text):
        return self.classes.get(text) is not None

    def _trait(self, traits, mn, short, call):
        found = None
        for t in traits:
            if t.kind == SETTER or t.kind in (CLASS, FUNCTION) or (t.kind == METHOD) != call:
                continue
            if t.name == mn:
                return t
            if found is None and self.names.short(t.name) == short:
                found = t
        return found

    def _value(self, t, call):
        index = t.type_name if t.kind in (SLOT, CONST) else self.abc.methods[t.method].return_type
        text = self.names.ref(index, record=False) if index else None
        return None if text in (None, "*", "void") else (text, index)

    def member(self, text, mn, call=False, static=False, lexical=False):
        """the member with the multiname `mn` of an object of the class `text` (static: of the class itself; lexical: or of
        a class it extends, as its code sees them by their bare names), called or read
        -> (its type's text, its multiname) or None"""
        short = self.names.short(mn)
        seen, todo = set(), [text]
        while todo:
            text = todo.pop(0)
            pair = self.classes.get(text)
            if pair is None or text in seen:
                continue
            seen.add(text)
            inst, cls = pair
            t = self._trait(cls.traits if static else inst.traits, mn, short, call)
            if t is not None:
                return self._value(t, call)
            if static and not lexical:
                break
            todo += [self.names.ref(i, record=False) for i in
                     ([inst.super_name] if inst.super_name else []) + (list(inst.interfaces) if inst.flags & 4 else [])]
        return None
