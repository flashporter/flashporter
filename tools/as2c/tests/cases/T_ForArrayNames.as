// 2026-12-23, Hack Slash Crawl: entitytypes = new Array(); entitytypes["mob_pc"] = ...; for each (t in entitytypes) went over
// the numbered items only, so the sheets of the hero and the enemies were never drawn. An Array is a dynamic class: for each
// and for..in visit its named properties too, after the numbered items (avmplus ArrayObject::nextNameIndex)
package {
    public class T_ForArrayNames {
        private static var typed:Array = new Array();

        private static function show(o:*):String {
            var out:Array = [];
            for each (var v:* in o) {
                out.push(v);
            }
            var keys:Array = [];
            for (var k:String in o) {
                keys.push(k);
            }
            keys.sort();
            out.sort();
            return out.join(" ") + " | " + keys.join(" ");
        }

        private static function argumentsOf(... rest):String {
            return show(rest);
        }

        private static function old(a:int, b:int):String {
            var self:* = arguments.callee;
            return show(arguments) + " " + (self != null);
        }

        public static function run():void {
            typed["one"] = "a";
            typed["two"] = "b";
            trace(typed.length, show(typed));
            var n:int = 0;
            for each (var s:String in typed) {
                n++;
            }
            trace(n);
            typed.push("c", "d");
            trace(typed.length, show(typed));
            delete typed["one"];
            trace(show(typed));
            for (var k:String in typed) {
                delete typed["two"];
            }
            trace(show(typed));

            // without names nothing changes: holes are left out, an item added in the loop is visited
            var a:Array = [1, 2];
            a[4] = 5;
            trace(show(a));
            var sum:int = 0;
            for each (var x:int in a) {
                sum += x;
                if (a.length < 8) {
                    a.push(10);
                }
            }
            trace(sum);
            trace(argumentsOf(7, 8), "/", old(3, 4));
            trace(show(new <int>[4, 5]));
        }
    }
}
