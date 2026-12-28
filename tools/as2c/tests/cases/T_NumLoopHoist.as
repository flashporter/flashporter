package {
	public class T_NumLoopHoist {
		private var _mat:Vector.<Number>;

		public function T_NumLoopHoist() {
			_mat = new Vector.<Number>(4, true);
			_mat[0] = 2.0;
			_mat[1] = 0.5;
			_mat[2] = -1.5;
			_mat[3] = 3.25;
		}

		private function scanMinMax(v:Vector.<Number>):String {
			var n:uint = v.length;
			var i:uint = 0;
			var mn:Number = v[0];
			var mx:Number = v[0];
			while (i < n) {
				var x:Number = v[i];
				if (x < mn) mn = x;
				else if (x > mx) mx = x;
				i++;
			}
			return mn + "," + mx;
		}

		private function morph(src:Vector.<Number>, dst:Vector.<Number>):void {
			var n:int = src.length;
			var i:int = 0;
			while (i < n) {
				var a:Number = src[i];
				var b:Number = _mat[i & 3];
				dst[i] = a * b + 0.123456789012345;
				i++;
			}
		}

		private function writeBoth(a:Vector.<Number>, b:Vector.<Number>):void {
			var i:int = 0;
			var n:int = a.length;
			for (i = 0; i < n; i++) {
				a[i] = i + 0.111111111111;
				b[i] = b[i] + 10.0;
			}
		}

		private static function growArray(a:Array, n:int):void {
			var i:int = 0;
			while (i < n) {
				a[i] = i * 1.5 + 0.123456789012345;
				i++;
			}
		}

		private static function oobRead(v:Vector.<Number>):Number {
			var s:Number = 0;
			var i:int = 0;
			while (i <= v.length) {
				s += v[i];
				i++;
			}
			return s;
		}

		public static function run():void {
			var o:T_NumLoopHoist = new T_NumLoopHoist();
			// 1. Float32 (compact == 5) and double (compact == 2) read-only loops
			var f32:Vector.<Number> = new Vector.<Number>(6, true);
			f32[0] = 1.5; f32[1] = -2.25; f32[2] = 4.0; f32[3] = 0.0; f32[4] = 9.5; f32[5] = -7.75;
			trace("f32 " + o.scanMinMax(f32));

			var f64:Vector.<Number> = new Vector.<Number>(4, true);
			f64[0] = 0.123456789012345; f64[1] = -3.14159265358979; f64[2] = 2.71828182845904; f64[3] = 0.0;
			trace("f64 " + o.scanMinMax(f64));

			// 2. Separate src (float32) -> dst (starts float32, widens to double on iter 0)
			var dst:Vector.<Number> = new Vector.<Number>(6, true);
			o.morph(f32, dst);
			trace("morph " + Math.round(dst[0] * 1000) + "," + Math.round(dst[1] * 1000) + "," + Math.round(dst[2] * 1000));

			// 3. Aliased src == dst (in-place update)
			var inplace:Vector.<Number> = new Vector.<Number>(4, true);
			inplace[0] = 1.0; inplace[1] = 2.0; inplace[2] = 3.0; inplace[3] = 4.0;
			o.morph(inplace, inplace);
			trace("alias " + Math.round(inplace[0] * 1000) + "," + Math.round(inplace[1] * 1000) + "," + Math.round(inplace[3] * 1000));

			// 4. Two aliased written lists (a == b)
			var same:Vector.<Number> = new Vector.<Number>(3, true);
			o.writeBoth(same, same);
			trace("same " + Math.round(same[0] * 100) + "," + Math.round(same[1] * 100) + "," + Math.round(same[2] * 100));

			// 5. Growing Array inside hoisted loop (reallocation refresh)
			var arr:Array = [0.123456789012345];
			growArray(arr, 16);
			trace("grow " + arr.length + "," + Math.round(arr[15] * 1000));

			// 6. Out-of-bounds Vector RangeError preserved
			var caught:Boolean = false;
			try {
				oobRead(f32);
			} catch (e:Error) {
				caught = true;
			}
			trace("oob " + caught);
		}
	}
}
