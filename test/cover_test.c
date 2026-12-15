#include "../src/od2.h"
#include <stdio.h>
#include <assert.h>
int main(int argc,char **argv) {
    CoverArt art;
    assert(argc==7);
    for (int i=1;i<argc;i++) {
        cover_load(&art,argv[i]);
        printf("cover %s: %d\n",argv[i],art.valid);
        assert(art.valid==(i!=5));
        if (art.valid) {
            unsigned c=art.pixels[1152];
            if (i%2) assert((c>>11)>25 && (c&31)<5);
            else assert((c&31)>25 && (c>>11)<5);
        }
    }
}
