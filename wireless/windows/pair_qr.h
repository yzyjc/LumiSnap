#pragma once
#include "protocol.h"
#include <algorithm>

namespace discovery {
// Fixed QR v3-L, byte mode, one RS block, mask 0. No image or key on disk.
struct PairQr {
    static constexpr int side=29;
    bool black[side][side]{};
    static BYTE product(int a,int b){
        int v=0;
        for(;b;b>>=1){
            if(b&1)v^=a;
            a=(a<<1)^((a&128)?0x11d:0);
        }
        return BYTE(v);
    }
    PairQr(const Key& key,long long expires){
        BYTE data[70]{};
        int n=0;
        auto put=[&](unsigned value,int bits){
            while(bits--){data[n/8]|=BYTE(((value>>bits)&1)<<(7-n%8));++n;}
        };
        const auto prefix="LUMI1:"+std::to_string(expires)+":";
        if(prefix.size()!=17)throw std::runtime_error("time");
        put(4,4);put(49,8);
        for(char c:prefix)put(c,8);
        for(auto b:key)for(int i:{b>>4,b&15})put("0123456789ABCDEF"[i],8);
        put(0,4);
        for(int i=0;n<440;i++)put(i%2?0x11:0xec,8);
        BYTE gen[16]{1},root=1;
        for(int d=0;d<15;d++){
            for(int j=d+1;j>0;j--)gen[j]^=product(gen[j-1],root);
            root=product(root,2);
        }
        for(int i=0;i<55;i++){
            BYTE factor=data[i]^data[55];
            for(int j=0;j<15;j++)data[55+j]=BYTE((j<14?data[56+j]:0)^product(gen[j+1],factor));
        }
        bool reserved[side][side]{};
        auto mark=[&](int x,int y,bool b){
            if(x>=0 && x<side && y>=0 && y<side){reserved[y][x]=true;black[y][x]=b;}
        };
        for(int j=0;j<side;j++){mark(j,6,j%2==0);mark(6,j,j%2==0);}
        for(int k=0;k<3;k++)for(int y=-4;y<=4;y++)for(int x=-4;x<=4;x++){
            int r=std::max(abs(x),abs(y));
            mark((k==1?25:3)+x,(k==2?25:3)+y,r!=2 && r!=4);
        }
        for(int y=-2;y<=2;y++)for(int x=-2;x<=2;x++)mark(22+x,22+y,std::max(abs(x),abs(y))!=1);
        for(int i=0;i<15;i++){
            bool b=(0x77c4>>i)&1;
            if(i<8){mark(8,i<6?i:i+1,b);mark(28-i,8,b);}
            else{mark(i==8?7:14-i,8,b);mark(8,14+i,b);}
        }
        mark(8,21,true);
        n=0;
        bool up=true;
        for(int col=28;col>0;col-=2){
            if(col==6)--col;
            for(int row=0;row<side;row++)for(int x=col;x>=col-1;--x){
                int y=up?28-row:row;
                if(reserved[y][x])continue;
                bool bit=n<560 && ((data[n/8]>>(7-n%8))&1);
                black[y][x]=bit^((x+y)%2==0);++n;
            }
            up=!up;
        }
        SecureZeroMemory(data,sizeof(data));
    }
    ~PairQr(){SecureZeroMemory(black,sizeof(black));}
};
}
