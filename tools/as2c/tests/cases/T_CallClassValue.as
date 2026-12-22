// 2026-12-22, Battle Panic: var kind:* = unit is Villager ? Villager : Goblin; kind(unit).rate. A Class held in a variable and
// called converts, as Villager(unit) does; the C code said it was no function and gave undefined.
package {
    public class T_CallClassValue {
        public static function run():void {
            var kind:* = Villager;
            var unit:Object = new Villager();
            trace(kind(unit).rate, kind(unit) == unit);
            kind = Base;
            trace(kind(unit).rate, kind(null), kind(undefined));
            kind = Goblin;
            try {
                trace(kind(unit).rate);
            } catch (e:Error) {
                trace(e.name, e.errorID);
            }
            kind = int;
            trace(kind("12.7") + 1);
            kind = Number;
            trace(kind("12.5") + 1);
            kind = String;
            trace(kind(12) + 1, kind(null));
            kind = Boolean;
            trace(kind(""), kind("a"));
            kind = Object;
            trace(kind(unit) == unit, kind(5));
            kind = Array;
            trace(kind(1, 2, 3).length);
            var made:Array = [Villager, Goblin];
            trace(made[0](unit).rate);
        }
    }
}

class Base {
    public var rate:Number = 2;
}

class Villager extends Base {
    public function Villager() { rate = 3; }
}

class Goblin extends Base {
}
