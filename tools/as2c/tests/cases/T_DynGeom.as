// 2026-12-22: a method of a Point or a Rectangle held as an untyped value gave undefined and a warning (found with
// Battle Panic's getColorBoundsRect: any.getColorBoundsRect(...).isEmpty())
package {
    import flash.geom.Point;
    import flash.geom.Rectangle;

    public class T_DynGeom {
        public static function run():void {
            var r:* = new Rectangle(1, 2, 10, 20);
            trace(r.isEmpty(), r.contains(5, 5), r.containsPoint(new Point(11, 2)), r.clone());
            r.inflate(1, 2);
            r.offset(3, 0);
            trace(r, r.intersects(new Rectangle(0, 0, 4, 4)), r.union(new Rectangle(0, 0, 4, 4)), r.equals(r.clone()));
            var all:Array = [new Point(3, 4), r];
            trace(all[0].add(new Point(1, 1)), all[0].subtract(new Point(1, 1)), all[0].equals(new Point(3, 4)));
            all[0].normalize(10);
            all[1].setTo(0, 0, 0, 5);
            trace(all[0], all[1].isEmpty(), r);
            try {
                trace(all[0].add(null));
            } catch (e:TypeError) {
                trace(e.errorID);
            }
        }
    }
}
