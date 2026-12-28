package io.github.yzyjc.lumisnap;

final class CameraMath {
    static int posture(int previous,int degrees){
        if(degrees<0)return previous;
        int next=(((degrees+45)/90)*90)%360;
        int distance=Math.abs(degrees-next);
        // Keep the last quadrant near diagonal boundaries to avoid rapid flips.
        if(previous>=0 && Math.min(distance,360-distance)>35)return previous;
        return next;
    }
}
