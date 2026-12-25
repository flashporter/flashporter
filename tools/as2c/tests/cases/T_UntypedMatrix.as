package
{
	import flash.display.Sprite;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Point;
	import flash.utils.getQualifiedClassName;

	// 2026-12-25, Icarus Needs: `levelTransform.color = 0xFF6666` with levelTransform:* did nothing, so its levels had no colour of
	// their own: a Matrix and a ColorTransform held without a type had no members and no methods
	public class T_UntypedMatrix
	{
		public static var kept:Matrix = new Matrix(1, 2, 3, 4, 5, 6);
		public var colour:ColorTransform = new ColorTransform(0.5, 1, 1, 1, 10, 0, 0, 0);

		public static function run():void
		{
			var s:Sprite = new Sprite();
			var t:* = s.transform.colorTransform;
			t.color = 0xFF6633;
			trace(t.redMultiplier, t.redOffset, t.greenOffset, t.blueOffset, t.color.toString(16));
			s.transform.colorTransform = t;
			trace(s.transform.colorTransform.color.toString(16));
			t.alphaMultiplier = 0.25;
			t.concat(new ColorTransform(1, 1, 1, 2));
			trace(t.alphaMultiplier, t);
			var m:* = new Matrix();
			m.tx = 7;
			m.scale(2, 3);
			m.translate(1, 1);
			trace(m.a, m.d, m.tx, m.ty, m);
			var other:Object = m.clone();
			other.concat(new Matrix(1, 0, 0, 1, 10, 20));
			trace(other.tx, other.ty, m.tx, m.transformPoint(new Point(1, 1)), m.deltaTransformPoint(new Point(1, 1)));
			other.invert();
			trace(other.a, other.tx, other.hasOwnProperty("tx"), "b" in other, "x" in other);
			other.identity();
			other.rotate(0);
			trace(other.toString());
			other.setTo(1, 2, 3, 4, 5, 6);
			other.createBox(2, 2, 0, 3, 4);
			trace(other);
			other.copyFrom(kept);
			trace(other);
			trace(getQualifiedClassName(m), getQualifiedClassName(t));
			trace(m is Matrix, m is ColorTransform, t is ColorTransform, t is Matrix, (m as ColorTransform) == null);
			var kind:Class = Matrix;
			trace(m is kind, t is kind, new Point(1, 2) is kind, s is kind);
			kind = Point;
			trace(m is kind, new Point(1, 2) is kind);
			// in a list, a dictionary and a field asked for by name
			var list:Array = [m, t];
			list[0].tx = 40;
			trace(m.tx, list[1].redOffset);
			var o:Object = new T_UntypedMatrix();
			o["colour"]["redOffset"] = 20;
			trace(o["colour"].redOffset, o["colour"] is ColorTransform);
			o["colour"] = t;
			trace((o as T_UntypedMatrix).colour.greenOffset);
			var c:* = T_UntypedMatrix;
			trace(c["kept"]["ty"]);
			try
			{
				o["colour"] = m;
				trace("no error");
			}
			catch (e:TypeError)
			{
				trace("TypeError", e.errorID);
			}
		}
	}
}
