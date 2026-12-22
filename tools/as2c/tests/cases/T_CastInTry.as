// 2026-12-22, Battle Panic: var a:Array = check(), where check():* gives "" when the address is right. Flash throws TypeError
// #1034 and the game goes on in the catch; the C code took the text for an Array and the game stayed locked.
package {
    public class T_CastInTry {
        private static function check(kind:int):* {
            switch (kind) {
                case 0: return "";
                case 1: return [1, 2];
                case 2: return null;
                case 3: return undefined;
                case 4: return 5;
            }
            return {length: 3};
        }

        public static function run():void {
            for (var i:int = 0; i < 6; i++) {
                var a:Array = null;
                try {
                    a = check(i);
                    trace(i, a == null ? "null" : String(a.length));
                } catch (e:Error) {
                    trace(i, e.errorID, a == null);
                }
            }
        }
    }
}
