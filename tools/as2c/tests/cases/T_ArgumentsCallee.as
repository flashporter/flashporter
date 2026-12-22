// 2026-12-22: arguments.callee was undefined in AS3 code. A listener that takes itself away with it stayed (12 games),
// and Battle Panic's address lock (arguments[a name worked out at run time] == this method) never opened.
package {
    import flash.events.Event;
    import flash.events.EventDispatcher;

    public class T_ArgumentsCallee {
        private var calls:int = 0;

        private function method(a:int, b:* = null):Boolean {
            calls++;
            return arguments[["cal", "lee"].join("")] == method && arguments.length == 1;
        }

        private static function fixed():Boolean {
            return arguments.callee == fixed;
        }

        public static function run():void {
            var d:EventDispatcher = new EventDispatcher();
            var count:int = 0;
            d.addEventListener("x", function(e:Event):void {
                count++;
                d.removeEventListener("x", arguments.callee);
            });
            d.dispatchEvent(new Event("x"));
            d.dispatchEvent(new Event("x"));
            trace(count, d.hasEventListener("x"));
            var t:T_ArgumentsCallee = new T_ArgumentsCallee();
            trace(t.method(1), t.method(1, 2), t.calls, fixed());
            var factorial:Function = function(n:int):int {
                return n < 2 ? 1 : n * arguments.callee(n - 1);
            };
            trace(factorial(5));
            var key:String = "callee";
            var same:Function = function():Boolean {
                return arguments[key] == same;
            };
            trace(same());
            // a function kept in an Array's property is called as one of its methods (it was "no such method")
            var list:Array = [1, 2];
            list.twice = function(n:int):int {
                return n * 2 + this.length;
            };
            trace(list.twice(4));
        }
    }
}
