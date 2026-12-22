// 2026-12-11: a call of a name nothing declares stopped the translation (an AS2C_TODO, so --strict failed).
// Naya's Quest: Main's constructor calls init() when stage is already set; no class of the SWF has it (the
// bytecode is `findpropstrict init`), and the game never takes that path. Flash Player throws
// ReferenceError #1065 when the code reaches such a call, and only then; the arguments are not evaluated,
// because the name is looked up first.
package {
	public class T_UndefinedCall {
		public static var evaluated:int = 0;

		public static function argument():int {
			evaluated++;
			return 1;
		}

		private static function call(reach:Boolean):void {
			if (reach)
				startEverything(argument());
			trace("past the call, reach = " + reach);
		}

		public static function run():void {
			call(false);
			try {
				call(true);
			} catch (e:ReferenceError) {
				trace(e.errorID);
				trace(e.message);
			}
			trace("arguments evaluated: " + evaluated);

			// a variable no source declares: read, #1065; set, a property of the global object, found from then on
			try {
				trace(sumOfAll + 1);
			} catch (e:ReferenceError) {
				trace(e.errorID, e.message);
			}
			sumOfAll = 5;
			sumOfAll += 2;
			trace(sumOfAll, sumOfAll / 2, function():* { return sumOfAll; }());

			var one:UndefinedDynamicSprite = new UndefinedDynamicSprite(), two:UndefinedDynamicSprite = new UndefinedDynamicSprite();
			try {
				one.take();
			} catch (e:ReferenceError) {
				trace(e.errorID);
			}
			one["angleOf"] = 1;
			one.put(2); // one's own
			two.put(3); // the global object's
			trace(one.take(), two.take(), two.hasOwnProperty("angleOf"));

			var clip:UndefinedCallSprite = new UndefinedCallSprite();
			try {
				clip.start(false);
				clip.start(true);
			} catch (e:ReferenceError) {
				trace(e.errorID);
			}
		}
	}
}
