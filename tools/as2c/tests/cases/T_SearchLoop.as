// for each (o in list) { if (o == v) .. }: the items that cannot be == v are skipped at once (as3rt.c List_skipTo). All that such a loop
// can tell stays as it was: which one is found, the variable after it, holes, null, and what == does with texts, numbers and XML.
package {
    public class T_SearchLoop {
        private var name:String;

        public function T_SearchLoop(name:String) {
            this.name = name;
        }

        public function toString():String {
            return name;
        }

        private static function has(list:*, what:Object):Boolean {
            var o:Object = null;
            for each (o in list) {
                if (o == what) {
                    return true;
                }
            }
            return false;
        }

        // the variable after the loop, how often the body ran
        private static function after(list:Array, what:Object):String {
            var o:* = "none";
            var times:int = 0;
            for each (o in list) {
                if (o == what)
                    times++;
            }
            return times + " " + o;
        }

        private static function typed(list:Array, what:T_SearchLoop, n:int):int {
            var o:T_SearchLoop;
            var found:int = 0;
            for each (o in list) {
                if (what === o && n > 0) {
                    found++;
                    n--;
                }
            }
            return found;
        }

        // the body changes the list and what is looked for
        private static function change(list:Array, a:T_SearchLoop, b:T_SearchLoop):String {
            var o:Object;
            var seen:String = "";
            var what:Object = a;
            for each (o in list) {
                if (o == what) {
                    seen += o;
                    what = b;
                    list.push(b);
                    if (list.length > 8) {
                        break;
                    }
                }
            }
            return seen + " " + list.length;
        }

        public static function run():void {
            var a:T_SearchLoop = new T_SearchLoop("a"), b:T_SearchLoop = new T_SearchLoop("b"), c:T_SearchLoop = new T_SearchLoop("c");
            var list:Array = [a, b, null, undefined, a];
            trace(has(list, a), has(list, b), has(list, c), has(list, null), has([], a), has(null, a));
            trace(after(list, a), "|", after(list, b), "|", after(list, c), "|", after([], a));
            var holes:Array = [a, b];
            holes.length = 6;
            holes[4] = b;
            trace("holes", after(holes, b), "|", after(holes, c));
            holes = [];
            holes.length = 3;
            trace("only holes", after(holes, a));
            // an object beside a text or a number is asked for its own
            trace("text", has(["x", "a"], a), has(["x", "y"], a), has([1, 2], a), has([a, b], "b"), has([1, "2"], 2));
            var x:XML = <n>a</n>;
            trace("xml", has([b, x], "a"), has([b, x], x), has([b, x], <n>a</n>), has([x, x], a));
            trace("list", has([[1], [2]], [1]), has([list, a], list));
            var f:Function = a.toString;
            trace("method", has([b.toString, a.toString], f), has([b.toString], f));
            trace("typed", typed([a, b, a, a], a, 2), typed([a, b], c, 2));
            trace("changed", change([a, c, b], a, b));
            var v:Vector.<T_SearchLoop> = new <T_SearchLoop>[a, b];
            trace("vector", has(v, b), has(v, c));
            var o:Object = {one: a};
            trace("object", has(o, a), has(o, b));
        }
    }
}
