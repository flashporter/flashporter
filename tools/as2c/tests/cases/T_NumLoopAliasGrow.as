package {
	/* two names of one Vector in a loop that only calculates (as2c emit_opt.py hoist_num_lists): b grows it, a still writes to its items */
	public class T_NumLoopAliasGrow {
		private static function bumpAndGrow(a:Vector.<Number>, b:Vector.<Number>, n:int):void {
			var i:int = 0;
			var j:int = 1;
			while (i < n) {
				a[0] = a[0] + 1.5;
				b[j] = i * 0.5;
				i++;
				j++;
			}
		}
		public static function run():void {
			var arr:Vector.<Number> = new Vector.<Number>();
			arr.push(0.1);
			bumpAndGrow(arr, arr, 40);
			trace("first " + arr[0] + " length " + arr.length + " last " + arr[40]);
		}
	}
}
