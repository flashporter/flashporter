// a button's own class (character 3 of tests/timeline_case.py), for cases/T_SwfTimeline
package {
    import flash.display.SimpleButton;

    public dynamic class SwfButtonCase extends SimpleButton {
        public var stateInCtor:Boolean;

        public function SwfButtonCase() {
            super();
            stateInCtor = upState != null;
        }
    }
}
