// AS3 allows import statements inside class bodies (Away3D FP11: SegmentSet.as, OBJParser.as).
package {
	public class T_ClassBodyImport {
		import flash.geom.Point;

		public static function run():void {
			var p:Point = new Point(3, 4);
			var h:ClassBodyImportHelper = new ClassBodyImportHelper(p.x + p.y);
			trace(h.sum, h.origin.x, h.origin.y);
		}
	}
}

class ClassBodyImportHelper {
	import flash.geom.Point;

	public var sum:Number;
	public var origin:Point;

	public function ClassBodyImportHelper(s:Number) {
		sum = s;
		origin = new Point(1, 2);
	}
}
