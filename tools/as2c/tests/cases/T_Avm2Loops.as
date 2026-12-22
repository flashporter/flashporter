package
{
	import avm2.intrinsics.loops.*;

	// 2026-12-22, Samorost 1 (Starling's TouchProcessor): a for-each whose flow only a state machine can say was written
	// with hasNext() / nextValue(), names that nothing defined. This is what tools/as3export writes now.
	public class T_Avm2Loops
	{
		private static function walk(o:*):String
		{
			var out:String = "";
			var i:int = 0;
			while ((i = nextIndex(o, i)) != 0)
				out += nameAt(o, i) + "=" + valueAt(o, i) + ";";
			return out;
		}

		public static function run():void
		{
			var v:Vector.<String> = new <String>["a", "b", "c"];
			trace(walk(v));
			trace(walk({one: 1}));
			trace("[" + walk([]) + "]", "[" + walk(null) + "]");
			// a loop left early, and the same object walked inside its own loop's list
			var i:int = nextIndex(v, 0);
			trace(valueAt(v, i));
			trace(walk(v));
			var gone:Array = [1, 2, 3];
			i = 0;
			while ((i = nextIndex(gone, i)) != 0)
				gone.length = 0;
			trace(gone.length, i);
		}
	}
}
