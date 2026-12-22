package
{
	// 2026-12-19: a built-in Array / String method taken as a value (Bite Jacker's
	// param1.splice.apply(null, args)): the generic member path emitted Array_splice, which does not exist
	public class T_ArrayMethodValue
	{
		public static function run():void
		{
			var a:Array = [1, 2, 3, 4];
			var f:Function = a.splice;
			var gone:* = f.apply(null, [1, 2]);
			trace(a.length, a[0], a[1], gone.length, gone[0], gone[1]);
			var s:String = "hello";
			var g:Function = s.charAt;
			trace(g.call(null, 1), g.apply(null, [4]));
			trace(a.indexOf.apply(a, [4]));
			// 2026-12-22, Samorost 1: the same of a Vector (Starling's ColorMatrixFilter: mUserMatrix.push.apply(mUserMatrix,
			// IDENTITY) was undefined.apply, a TypeError) and of untyped values
			var v:Vector.<Number> = new <Number>[1];
			v.push.apply(v, [2.5, 3]);
			trace(v.length, v);
			var any:* = a;
			any.push.apply(any, [9, 8]);
			trace(any.length, any.join("-"), any.nothing);
			any = s;
			trace(any.toUpperCase.call(any), any.nothing);
		}
	}
}
