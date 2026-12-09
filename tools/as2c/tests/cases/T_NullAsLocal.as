package
{
	// a decompiled Haxe program writes its typed locals as `var x:* = null as T`
	public class T_NullAsLocal
	{
		private static function typed():String
		{
			var v:* = null as NL_Voice;
			var i:int = 0;
			var sum:* = 0;
			var all:Array = [new NL_Voice(3), new NL_Voice(4), null];
			trace(v == null, v);
			while (i < 2)
			{
				v = all[i++];
				v.pos += 10;
				v.on = v.pos > 13;
				v.next = all[1];
				sum += v.pos * 2;
			}
			trace(all[0].pos, all[1].pos, all[0].on, all[1].on, all[0].next.pos);
			v = all[2];
			try
			{
				v.pos = 1;
			}
			catch (e:Error)
			{
				trace("null", e.errorID);
			}
			v = new NL_Voice(7);
			return sum + "/" + v.pos + "/" + (v is NL_Voice);
		}

		// the decompiler used one variable for two things: it stays untyped
		private static function mixed():String
		{
			var v:* = null as NL_Voice;
			v = new NL_Voice(5);
			var s:String = "" + v.pos;
			v = 12;
			v += 1;
			return s + "/" + v;
		}

		private static function closure():int
		{
			var v:* = null as NL_Voice;
			var f:Function = function():void
			{
				v.pos++;
			};
			v = new NL_Voice(1);
			f();
			f();
			return v.pos;
		}

		public static function run():void
		{
			trace(typed());
			trace(mixed());
			trace(closure());
			// a null Array's item: TypeError #1009 in Flash (it was undefined)
			var none:Array = null;
			try
			{
				trace(none[0]);
			}
			catch (e:Error)
			{
				trace("array", e.errorID);
			}
		}
	}
}
