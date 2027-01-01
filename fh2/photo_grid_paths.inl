#define GUIDE(id,transform,paths,w,b) \
    "<Canvas Width=\"1920\" Height=\"1080\"" SHOW_PART("Grid" id "White") ">" transform paths("#FFFFFF") "</Canvas>" \
    "<Canvas Width=\"1920\" Height=\"1080\"" SHOW_PART("Grid" id "Black") ">" transform paths("#000000") "</Canvas>"
#include "shared/photo_grid_paths.inl"
