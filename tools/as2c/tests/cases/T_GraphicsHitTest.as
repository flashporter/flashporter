// Exact dynamic Graphics polygon and stroke hitTestPoint(shapeFlag=true).
package {
    import flash.display.Shape;
    import flash.display.Sprite;

    public class T_GraphicsHitTest {
        public static function run():void {
            // 1. Filled triangle: (0,0) -> (100,0) -> (0,100).
            var tri:Shape = new Shape();
            tri.graphics.beginFill(0xFF0000);
            tri.graphics.moveTo(0, 0);
            tri.graphics.lineTo(100, 0);
            tri.graphics.lineTo(0, 100);
            tri.graphics.endFill();
            trace(tri.hitTestPoint(20, 20, true), tri.hitTestPoint(80, 80, true), tri.hitTestPoint(80, 80, false));

            // 2. Compound even-odd subpath (donut: outer 0..100, inner hole 30..70).
            var donut:Sprite = new Sprite();
            donut.graphics.beginFill(0x00FF00);
            donut.graphics.drawRect(0, 0, 100, 100);
            donut.graphics.drawRect(30, 30, 40, 40);
            donut.graphics.endFill();
            trace(donut.hitTestPoint(15, 50, true), donut.hitTestPoint(50, 50, true), donut.hitTestPoint(50, 50, false));

            // 3. Diagonal stroke without endFill().
            var lineShape:Shape = new Shape();
            lineShape.graphics.lineStyle(6, 0x0000FF);
            lineShape.graphics.moveTo(0, 0);
            lineShape.graphics.lineTo(100, 100);
            trace(lineShape.hitTestPoint(50, 50, true), lineShape.hitTestPoint(50, 52, true),
                  lineShape.hitTestPoint(10, 90, true));

            // 4. Rotated + scaled container wrapping a filled triangle.
            var childTri:Shape = new Shape();
            childTri.graphics.beginFill(0x112233);
            childTri.graphics.moveTo(0, 0);
            childTri.graphics.lineTo(20, 0);
            childTri.graphics.lineTo(0, 20);
            childTri.graphics.endFill();
            var wrap:Sprite = new Sprite();
            wrap.x = 100;
            wrap.y = 50;
            wrap.scaleX = 2;
            wrap.scaleY = 2;
            wrap.rotation = 90;
            wrap.addChild(childTri);
            // Local (5,5) -> (90,60) inside; local (15,15) -> (70,80) outside triangle.
            var beforeCollapse:Boolean = wrap.hitTestPoint(90, 60, true);
            var outTriangle:Boolean = wrap.hitTestPoint(70, 80, true);
            wrap.scaleX = 0;
            trace(beforeCollapse, outTriangle, wrap.hitTestPoint(90, 60, true));

            // 5. Zero-alpha fill still hits geometrically.
            var ghost:Shape = new Shape();
            ghost.graphics.beginFill(0xFF0000, 0);
            ghost.graphics.moveTo(0, 0);
            ghost.graphics.lineTo(40, 0);
            ghost.graphics.lineTo(0, 40);
            ghost.graphics.endFill();
            trace(ghost.hitTestPoint(10, 10, true), ghost.hitTestPoint(35, 35, true));
        }
    }
}
