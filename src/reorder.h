#pragma once
#include "view.h"
#include <cmath>
#include <map>
#include <numeric>

namespace tis::reorder {
using Gdiplus::PointF;

struct Block {
    RectF bounds;
    int column=0;
    int count=0;
    int savedColumn=0;
    bool shifted=false;
    bool plain=false; // The only group of a folder, without a title: no room is kept for one.
    vector<int> lines; // In the menu, how far each row reaches. In a folder, how many tiles start on it.
    vector<int> reach; // How far each row reaches, in places: empty places count, and tiles that span several.
    vector<int> places; // Where each tile sits, in reading order: row*across+column.
    vector<Span> spans; // The places each tile takes from its own. One in a folder.
    GroupPosition place{};
    GroupPosition preferred{};
};
struct Target {
    // In a group: group and tile index. Between groups: column and group index.
    int destination=-1;
    int before=-1;
    bool createGroup=false;
    int gap=0;
    GroupPosition place{};
    int onto=-1; // Tile that receives the lifted one in a folder.
    // Inside a folder, "before" counts from the start of this row. A fresh row is inserted.
    int row=-1;
    bool fresh=false;
    // In a group of the menu: the place that receives the tile, in reading order. When it is
    // vacant nothing else moves, and the place the tile leaves stays empty.
    int slot=-1;
    bool vacant=false;
    bool operator==(const Target& other) const {
        return destination==other.destination && before==other.before &&
               createGroup==other.createGroup && gap==other.gap && place==other.place &&
               onto==other.onto && row==other.row && fresh==other.fresh &&
               slot==other.slot && vacant==other.vacant;
    }
};

// Insertion index for a point relative to the first tile. A neighbour gives way
// once the pointer has crossed a quarter of its cell. Groups and folders share it.
inline int insertion(const PointF& p,int across,float step,int lifted) {
    const int row=static_cast<int>(p.Y/step);
    float bias=.5f;
    if (lifted>=0) {
        const int cell=row*across+static_cast<int>(p.X/step);
        if (cell!=lifted) bias=cell>lifted?.75f:.25f;
    }
    return row*across+static_cast<int>(p.X/step+bias);
}

// Whether two tiles share a place. Each is given by its own place and the places it takes from it.
inline bool overlap(int a,const Span& first,int b,const Span& second,int across) {
    return a%across<b%across+second.across && b%across<a%across+first.across &&
           a/across<b/across+second.down && b/across<a/across+first.down;
}
// In a folder the tiles follow one another and leave no empty place by choice: each takes the
// next place where it fits, its top left one when it spans several, and a tile may start a
// row early. This gives where each tile sits, in reading order: row*across+column.
inline vector<int> flow(const vector<Tile>& tiles,int across) {
    vector<int> result;
    result.reserve(tiles.size());
    vector<Span> sizes;
    sizes.reserve(tiles.size());
    int next=0;
    for (const auto& tile:tiles) {
        const auto size=spanOf(tile,across);
        int place=next;
        if (tile.newRow && place%across) place=(place/across+1)*across;
        const auto fits=[&] {
            if (place%across+size.across>across) return false;
            for (size_t i=0;i<result.size();++i)
                if (overlap(place,size,result[i],sizes[i],across)) return false;
            return true;
        };
        while (!fits()) ++place;
        result.push_back(place);
        sizes.push_back(size);
        next=place+1;
    }
    return result;
}
// How many tiles of a folder group start on each of its rows. A row that only a taller tile
// reaches has none.
inline vector<int> wrap(const vector<Tile>& tiles,int across) {
    const auto at=flow(tiles,across);
    int reached=1;
    for (size_t i=0;i<at.size();++i) reached=std::max(reached,at[i]/across+spanOf(tiles[i],across).down);
    vector<int> lengths;
    lengths.assign(reached,0);
    for (const int place:at) ++lengths[place/across];
    return lengths;
}
// In a group of the menu a tile may leave empty places before it, and may span several places
// from its own, which is its top left one. This gives where each tile sits, in reading order:
// row*across+column. A tile that does not fit where it is asked for, because the row ends or
// another tile is in the way, takes the next place where it fits. A row left entirely empty
// takes no room.
inline vector<int> places(const vector<Tile>& tiles,int across) {
    vector<int> result;
    result.reserve(tiles.size());
    vector<Span> sizes;
    sizes.reserve(tiles.size());
    int next=0,rows=0; // The place after the last tile, and how many rows the tiles reach.
    const auto fits=[&](int place,const Span& size) {
        if (place%across+size.across>across) return false;
        for (size_t i=0;i<result.size();++i)
            if (overlap(place,size,result[i],sizes[i],across)) return false;
        return true;
    };
    for (const auto& tile:tiles) {
        const auto size=spanOf(tile,across);
        int place=next+std::max(0,tile.skip);
        // No tile reaches past the rows counted so far: the rows between them and the place are empty.
        const int emptyRows=place/across-rows;
        if (emptyRows>0) place-=emptyRows*across;
        while (!fits(place,size)) ++place;
        result.push_back(place);
        sizes.push_back(size);
        next=place+1;
        rows=std::max(rows,place/across+size.down);
    }
    return result;
}
// Puts the tiles in the reading order of their places and stores the empty places between them.
inline void seat(vector<Tile>& tiles,const vector<int>& at) {
    vector<size_t> order(tiles.size());
    std::iota(order.begin(),order.end(),size_t{0});
    std::stable_sort(order.begin(),order.end(),[&at](size_t a,size_t b) {return at[a]<at[b];});
    vector<Tile> seated;
    seated.reserve(tiles.size());
    int next=0;
    for (const size_t i:order) {
        tiles[i].skip=std::max(0,at[i]-next);
        next=std::max(next,at[i])+1;
        seated.push_back(std::move(tiles[i]));
    }
    tiles=std::move(seated);
}
struct Cell {int row=0,column=0;};
inline Cell cell(const vector<int>& lines,int i) {
    int row=0;
    while (row+1<static_cast<int>(lines.size()) && i>=lines[row]) i-=lines[row++];
    return {row,i};
}
using Lines=vector<vector<Tile>>;
inline Lines split(vector<Tile> tiles,int across) {
    Lines lines;
    auto next=std::make_move_iterator(tiles.begin());
    for (const int length:wrap(tiles,across)) {
        lines.emplace_back(next,next+length);
        next+=length;
    }
    return lines;
}
// Removes a tile. The others keep their rows.
inline Tile pull(Lines& lines,const Cell& from) {
    auto& row=lines[from.row];
    auto pulled=std::move(row[from.column]);
    row.erase(row.begin()+from.column);
    pulled.newRow=false;
    return pulled;
}
// Empty rows vanish. The first tile of a row starts it early only where it would otherwise
// follow the tile before it on the same row: after a full row the tiles flow on by themselves.
inline vector<Tile> join(Lines lines,int across) {
    vector<Tile> tiles;
    for (auto& line:lines) {
        for (auto& tile:line) {
            const bool starts=&tile==&line.front() && !tiles.empty();
            tile.newRow=false;
            tiles.push_back(std::move(tile));
            if (!starts) continue;
            const auto at=flow(tiles,across);
            tiles.back().newRow=at.back()/across<=at[at.size()-2]/across;
        }
    }
    return tiles;
}
// Whether a row of a folder holds more than fits on it: its last tiles then start another row.
inline bool overfull(const Lines& lines,size_t row,int across) {
    const auto count=lines[row].size();
    if (count<2) return false;
    const auto tiles=join(Lines(lines.begin(),lines.begin()+static_cast<Lines::difference_type>(row)+1),across);
    const auto at=flow(tiles,across);
    return at.back()/across!=at[at.size()-count]/across;
}

// Which ways the menu may scroll. Sideways, groups keep the column they were given even past
// the right edge. Where the menu may not scroll down, a column that is full continues in the
// next one, and what still does not fit gets smaller tiles: see Board::fitted.
struct Scroll {
    bool vertical=true,horizontal=false;
};
// All positions are in unscrolled logical pixels. The initial board stays
// immutable during a gesture so a moving neighbour never moves the hit test.
struct Board {
    static constexpr int farthest=64; // Columns a board that scrolls sideways may hold.
    int across,columns;
    int reachable=1; // Columns a group may stand in: those on screen, or more when the menu scrolls sideways.
    float left,step,span,pitch,limit=0;
    float reach=0; // How far the menu scrolls sideways.
    Scroll scroll{};
    bool packed=false; // The groups fill one column after another, whatever place they were given.
    Gdiplus::SizeF viewport;
    float right,gutter;
    bool anchored=false;
    bool inFolder=false;
    vector<Block> blocks;
    static constexpr float headerStep=64.f;
    static constexpr float top=56.f, spacingY=12.f;
    float slotHeight() const { return 56+step-4+spacingY; }

    float horizontal(const GroupPosition& pos) const {
        return left+static_cast<float>(pos.cell)*step+static_cast<float>(pos.gutters)*gutter;
    }
    float vertical(const GroupPosition& pos) const {
        return top+static_cast<float>(pos.rows)*step+static_cast<float>(pos.headers)*headerStep;
    }
    static int rows(const Block& b) {return static_cast<int>(b.lines.size());}
    static int cells(const Block& b) {return std::max(1,*std::max_element(b.reach.begin(),b.reach.end()));}
    void update(Block& b) const {
        b.bounds.X=horizontal(b.place);
        b.bounds.Y=vertical(b.place);
    }
    static void below(GroupPosition& pos,const Block& obstacle) {
        pos.rows=obstacle.place.rows+rows(obstacle);
        pos.headers=obstacle.place.headers+1;
    }
    static void after(GroupPosition& pos,const Block& obstacle) {
        pos.cell=obstacle.place.cell+cells(obstacle);
        pos.gutters=obstacle.place.gutters+1;
    }
    static bool overlaps(const RectF& a,const RectF& b) {
        return a.X<b.GetRight()+3.99f && b.X<a.GetRight()+3.99f &&
               a.Y<b.GetBottom()+spacingY-.01f && b.Y<a.GetBottom()+spacingY-.01f;
    }
    // Place the lifted block first. Each subsequent collision advances past
    // a fixed right or bottom edge. Never pull a group into an unrelated hole.
    void settle(int priority) {
        vector<int> order(blocks.size());
        std::iota(order.begin(),order.end(),0);
        std::stable_sort(order.begin(),order.end(),[&](int a,int b) {
            if (a==priority || b==priority) return a==priority && b!=priority;
            const auto& first=blocks[a].bounds;
            const auto& second=blocks[b].bounds;
            return first.X==second.X?first.Y<second.Y:first.X<second.X;
        });
        for (auto current=order.begin();current!=order.end();++current) {
            auto& block=blocks[*current];
            const auto start=block.place;
            bool downward=false;
            for (;;) {
                const auto hit=std::find_if(order.begin(),current,[&](int i) {
                    return overlaps(block.bounds,blocks[i].bounds);
                });
                if (hit==current) break;
                const auto& obstacle=blocks[*hit];
                block.shifted=true;
                if (!downward) {
                    after(block.place,obstacle);
                    if (horizontal(block.place)+block.bounds.Width>right) {
                        block.place=start;
                        downward=true;
                    }
                } else below(block.place,obstacle);
                update(block);
            }
        }
    }

    Board(const vector<Group>& groups,int perRow,float width,float height)
        : Board(groups,perRow,Gdiplus::SizeF(width,height),-1) {}
    // "largest" caps the side of a tile: fitted() lowers it until the board fits. The tiles may get
    // as small as "least" for four groups to stand side by side.
    Board(const vector<Group>& groups,int perRow,const Gdiplus::SizeF& size,int priority,Scroll way={},float largest=128.f,bool pack=false,float least=80.f)
        : across(perRow),scroll(way),packed(pack),viewport(size),right(size.Width-12) {
        const auto width=size.Width;
        left=width>=700?86.f:62.f;
        const float cellsPerRow=static_cast<float>(across);
        step=std::clamp(std::floor((width-left-20)/cellsPerRow),8.f,std::max(8.f,largest));
        span=step*cellsPerRow-4;
        columns=std::max(1,static_cast<int>((width-left+16)/(span+50)));
        constexpr float gap=32.f;
        if (columns<4) {
            const float available=(width-2*left-3*gap)/4;
            const float compact=std::floor((available+4)/cellsPerRow);
            if (compact>=least) {
                step=std::min(step,compact);
                span=step*cellsPerRow-4;
                columns=4;
            }
        }
        const float countFit=static_cast<float>(columns);
        float spacing=columns>1?std::clamp((width-2*left-span*countFit)/(countFit-1),gap,76.f):0.f;
        pitch=span+spacing;
        gutter=spacing>0?spacing-4:0;
        while (columns>1 && left+static_cast<float>(columns)*pitch-spacing>right) --columns;
        reachable=columns;
        if (scroll.horizontal) {
            // The screen no longer bounds the board: its last column does.
            reachable=std::max(columns,farthest);
            right=left+static_cast<float>(reachable)*pitch;
        }
        arrange(groups,priority);
        if (scroll.horizontal)
            reach=std::accumulate(blocks.begin(),blocks.end(),0.f,[width](float previous,const Block& b) {
                return std::max(previous,b.bounds.GetRight()+24-width);
            });
    }
    // The board of the menu. Where the menu may not scroll down, what the columns cannot hold
    // is made to fit: the tiles get smaller until it does. If the smallest tiles are not enough,
    // the groups give up their places and fill one column after another. In a menu that is resized
    // the tiles are steady: they do not follow its width, as long as one group fits.
    static Board fitted(const vector<Group>& groups,int perRow,const Gdiplus::SizeF& size,int priority,Scroll way,bool steady=false) {
        constexpr float smallest=24;
        for (const bool pack:{false,true}) {
            for (float largest=128.f;;) {
                Board board(groups,perRow,size,priority,way,largest,pack,steady?largest:80.f);
                if (way.vertical || board.limit<=0 || (pack && board.step<=smallest)) return board;
                if (board.step<=smallest) break;
                largest=board.step-2;
            }
        }
        return Board(groups,perRow,size,priority,way,smallest,true,steady?smallest:80.f);
    }
    // The groups of an open folder, with the tile size and width it may use.
    Board(const vector<Group>& groups,int perRow,float tileStep,const Gdiplus::SizeF& room)
        : across(perRow),columns(1),left(86),step(tileStep),span(tileStep*static_cast<float>(perRow)-4),
          pitch(span+32),viewport(room),right(left+room.Width),gutter(28),inFolder(true) {
        columns=std::max(1,static_cast<int>((room.Width+32)/pitch));
        reachable=columns;
        arrange(groups,-1);
    }
    void arrange(const vector<Group>& groups,int priority) {
        const auto height=viewport.Height;
        blocks.clear();

        // Old layouts keep their column breaks. Explicit coordinates take
        // precedence, even if the group preceding them has shrunk or vanished.
        const bool automatic=packed || std::none_of(groups.begin(),groups.end(),[](const Group& g){
            return g.columnBreak || g.column>=0;
        });
        anchored=!packed && std::any_of(groups.begin(),groups.end(),[](const Group& g){return g.position.cell>=0;});
        int col=0, saved=0;
        GroupPosition cursor{0};
        blocks.reserve(groups.size());
        for (const auto& group:groups) {
            Block b;
            b.count=static_cast<int>(group.tiles.size());
            b.places=inFolder?flow(group.tiles,across):places(group.tiles,across);
            int reached=1;
            for (size_t i=0;i<b.places.size();++i) {
                b.spans.push_back(spanOf(group.tiles[i],across));
                reached=std::max(reached,b.places[i]/across+b.spans[i].down);
            }
            b.reach.assign(reached,0);
            for (size_t i=0;i<b.places.size();++i)
                for (int row=0;row<b.spans[i].down;++row) {
                    auto& line=b.reach[b.places[i]/across+row];
                    line=std::max(line,b.places[i]%across+b.spans[i].across);
                }
            b.lines=inFolder?wrap(group.tiles,across):b.reach;
            b.plain=inFolder && groups.size()==1 && untitled(group.name);
            b.bounds.Width=static_cast<float>(cells(b))*step-4;
            b.bounds.Height=static_cast<float>(rows(b))*step+headerStep-spacingY;
            if (packed) {}
            else if (group.column>=0) saved=std::max(saved,group.column);
            else if (cursor.rows && group.columnBreak) ++saved;
            // A full column continues in the next one: on screen for a layout that arranges
            // itself, and as far as groups may go for a menu that may not scroll down.
            const int last=scroll.vertical?columns:reachable;
            if (cursor.rows && std::min(saved,reachable-1)==col && (automatic || !scroll.vertical) && col+1<last &&
                vertical(cursor)+b.bounds.Height>height-16) ++saved;
            if (col!=std::min(saved,reachable-1)) {
                col=std::min(saved,reachable-1);
                cursor={col*across,0,col};
            }
            if (!packed) {
                cursor.rows+=group.gap;
                cursor.headers+=group.gap;
            }
            b.column=col;
            b.savedColumn=saved;
            b.place=!packed && group.position.cell>=0?group.position:cursor;
            b.preferred=b.place;
            if (horizontal(b.place)+b.bounds.Width>right) {
                // Screen adaptation only. Do not overwrite the saved anchor.
                b.place.cell=(reachable-1)*across;
                b.place.gutters=reachable-1;
            }
            update(b);
            // A new, as yet unplaced group (e.g. new Windows pins) must not
            // move an existing group just because it comes last in the file.
            if (anchored && group.position.cell<0) {
                for (const auto& other:blocks) {
                    if (b.bounds.X>=other.bounds.GetRight() || b.bounds.GetRight()<=other.bounds.X ||
                        b.bounds.Y>=other.bounds.GetBottom()+spacingY) continue;
                    below(b.place,other);
                    update(b);
                }
            }
            blocks.push_back(b);
            cursor=b.place;
            below(cursor,b);
        }
        if (anchored) settle(priority);
        limit=std::accumulate(blocks.begin(),blocks.end(),0.f,[height](float previous,const Block& b) {
            return std::max(previous,b.bounds.GetBottom()+24-height);
        });
    }

    RectF tile(int g,int i) const {
        const auto& r=blocks[g].bounds;
        const auto& all=blocks[g].places;
        // Past the last tile: the places that follow it.
        const int count=static_cast<int>(all.size());
        const int place=i<count?all[i]:(count?all.back()+1:0)+i-count;
        const int row=place/across,column=place%across;
        const Span size=i<count?blocks[g].spans[i]:Span{};
        return {r.X+static_cast<float>(column)*step,r.Y+56+static_cast<float>(row)*step,
                static_cast<float>(size.across)*step-4,static_cast<float>(size.down)*step-4};
    }

    GroupPosition snap(const PointF& origin,const RectF& shape,int lifted) const {
        const auto x=std::clamp(origin.X,left,std::max(left,right-shape.Width));
        const auto y=std::max(top,origin.Y);
        GroupPosition pos{0};
        const auto slots=static_cast<int>(std::round((y-top)/slotHeight()));
        pos.rows=pos.headers=slots;
        auto alignX=[&](GroupPosition base) {
            const auto start=horizontal(base);
            const auto offset=std::max(0.f,std::round((x-start)/step));
            const auto room=std::floor((right-shape.Width-start)/step);
            if (room<0) return;
            pos.cell=base.cell+static_cast<int>(std::min(offset,room));
            pos.gutters=base.gutters;
        };
        alignX(pos);
        float best=std::abs(vertical(pos)-y);
        auto consider=[&](const GroupPosition& line) {
            const auto distance=std::abs(vertical(line)-y);
            if (distance<best) {
                best=distance;
                pos.rows=line.rows;
                pos.headers=line.headers;
            }
        };
        // A neighbour's row must not cut through a group under the pointer.
        auto alignRow=[&](const GroupPosition& line) {
            const auto edge=vertical(line);
            const bool cuts=std::any_of(blocks.begin(),blocks.end(),[&](const Block& b) {
                return (lifted<0 || &b!=&blocks[lifted]) &&
                       b.bounds.GetRight()>x+step*.5f && b.bounds.X<x+shape.Width-step*.5f &&
                       edge>b.bounds.Y+.01f && edge<b.bounds.GetBottom()+spacingY-.01f;
            });
            if (!cuts) consider(line);
        };
        // Vertical slots start again at the foot of a multi-row group. Groups
        // in other columns also offer their top and foot as shared rows.
        for (int i=0;i<static_cast<int>(blocks.size());++i) {
            const auto& b=blocks[i];
            auto candidate=b.place;
            if (i==lifted) {
                consider(candidate);
                continue;
            }
            if (x>=b.bounds.GetRight() || x+shape.Width<=b.bounds.X) {
                alignRow(candidate);
                below(candidate,b);
                alignRow(candidate);
                continue;
            }
            if (y>=b.bounds.GetBottom()-slotHeight()*.5f) {
                below(candidate,b);
                const auto extra=std::max(0,static_cast<int>(std::round((y-vertical(candidate))/slotHeight())));
                candidate.rows+=extra;
                candidate.headers+=extra;
            }
            consider(candidate);
        }
        if (lifted>=0 && pos.rows==blocks[lifted].place.rows && pos.headers==blocks[lifted].place.headers) {
            // A lateral drag keeps the tile pitch from the original title,
            // even across a former column boundary.
            auto base=blocks[lifted].place;
            base.cell=0;
            if (horizontal(base)<=x) alignX(base);
        }
        // An adjacent short group provides an earlier start than the next
        // whole column. Check the entire height, not just the title row.
        float edge=left;
        const auto snappedY=vertical(pos);
        for (int i=0;i<static_cast<int>(blocks.size());++i) {
            if (i==lifted) continue;
            const auto& b=blocks[i];
            if (snappedY>=b.bounds.GetBottom()+spacingY ||
                snappedY+shape.Height+spacingY<=b.bounds.Y) continue;
            if (b.bounds.GetRight()<=x+step*.5f && b.bounds.GetRight()>edge) {
                edge=b.bounds.GetRight();
                auto base=pos;
                after(base,b);
                alignX(base);
            }
        }
        // Retain alignment with a whole column when explicitly aimed at it.
        // Empty rows otherwise have a continuous tile grid from the left.
        const auto col=std::clamp(static_cast<int>(std::round((x-left)/pitch)),0,reachable-1);
        const GroupPosition column{col*across,pos.rows,col,pos.headers};
        const float distance=std::abs(horizontal(column)-x);
        if (distance<step*.2f && distance<std::abs(horizontal(pos)-x) &&
            horizontal(column)>=edge && horizontal(column)+shape.Width<=right) pos=column;
        if (lifted>=0 && std::abs(x-shape.X)<step*.5f) {
            pos.cell=blocks[lifted].place.cell;
            pos.gutters=blocks[lifted].place.gutters;
        }
        return pos;
    }

    // Near the line between two rows, or past the first and last ones, a tile
    // makes a new row. A title sends it to the end of its group.
    Target rowTarget(const PointF& p,int g,int source,int index) const {
        const auto& b=blocks[g];
        const auto last=static_cast<int>(b.lines.size());
        const float y=p.Y-b.bounds.Y-56+2;
        Target result{g,0};
        if (y<-20 && !b.plain) {
            result.fresh=b.reach.back()>=across;
            result.row=result.fresh?last:last-1;
            result.before=result.fresh?0:b.lines.back();
            return result;
        }
        const int nearest=std::clamp(static_cast<int>(std::floor(y/step+.5f)),0,last);
        const float line=static_cast<float>(nearest)*step;
        if (std::abs(y-line)<=step*.12f || (nearest==0 && y<line) || (nearest==last && y>line)) {
            result.row=nearest;
            result.fresh=true;
            return result;
        }
        result.row=static_cast<int>(y/step);
        const float x=std::clamp(p.X-b.bounds.X,0.f,static_cast<float>(across)*step-1);
        const auto from=g==source?cell(b.lines,index):Cell{-1};
        result.before=rowInsertion(b,{result.row,from.row==result.row?from.column:-1},x);
        return result;
    }
    // The index a tile dropped at "x" takes among the tiles that start on a row of a folder
    // group: after those the pointer has passed. A tile is passed at its middle. On the row the
    // lifted tile comes from, a neighbour gives way once the pointer has crossed a quarter of
    // it. "to" gives the row, and the index the lifted tile has there, or -1.
    int rowInsertion(const Block& b,const Cell& to,float x) const {
        const int row=to.row,lifted=to.column;
        vector<int> starting;
        for (int i=0;i<b.count;++i) if (b.places[i]/across==row) starting.push_back(i);
        const auto start=[&](int i) {return static_cast<float>(b.places[i]%across)*step;};
        const auto width=[&](int i) {return static_cast<float>(b.spans[i].across)*step;};
        float passed=.5f;
        if (lifted>=0 && lifted<static_cast<int>(starting.size())) {
            const int own=starting[lifted];
            if (x<start(own)) passed=.75f;
            else if (x>=start(own)+width(own)) passed=.25f;
        }
        int before=0;
        for (const int i:starting) if (x>=start(i)+width(i)*passed) ++before;
        return before;
    }
    Target folderTarget(const PointF& p,int source,int index) const {
        const auto count=static_cast<int>(blocks.size());
        for (int i=0;i<count;++i) {
            auto area=blocks[i].bounds;
            area.Inflate(4,0);
            if (area.Contains(p)) return rowTarget(p,i,source,index);
        }
        // One more tile fits after a short row, and one more row below the last.
        for (int i=0;i<count;++i) {
            const auto& b=blocks[i];
            const auto& r=b.bounds;
            if (p.Y<r.Y || p.Y>=r.GetBottom()+step*.4f || p.X<r.X-4) continue;
            const int row=std::clamp(static_cast<int>((p.Y-r.Y-54)/step),0,rows(b)-1);
            if (p.X<r.X+static_cast<float>(std::min(across,b.reach[row]+1))*step) return rowTarget(p,i,source,index);
        }
        return {};
    }
    Target tileTarget(const PointF& p,int source,int index) const {
        if (inFolder) return folderTarget(p,source,index);
        for (int i=0;i<static_cast<int>(blocks.size());++i) {
            const auto& b=blocks[i];
            const auto& r=b.bounds;
            if (p.Y<r.Y || p.Y>=r.GetBottom() || p.X<r.X-4 || p.X>=r.GetRight()+4) continue;
            if (p.Y<r.Y+56) return {i,b.count};
            return placeTarget(p,i,source,index);
        }
        // Around its tiles a group keeps its full width and one more row, wherever no other
        // group stands. A tile dropped there joins it and leaves empty places behind.
        for (int i=0;i<static_cast<int>(blocks.size());++i) {
            const auto& b=blocks[i];
            const auto& r=b.bounds;
            const float x=p.X-r.X,y=p.Y-r.Y-56;
            if (x<-4 || x>=static_cast<float>(across)*step || y<0 || y>=static_cast<float>(rows(b)+1)*step) continue;
            const RectF place{r.X+std::floor(std::max(0.f,x)/step)*step,r.Y+56+std::floor(y/step)*step,step-4,step-4};
            if (place.GetRight()>right) continue;
            const bool taken=std::any_of(blocks.begin(),blocks.end(),[&](const Block& other) {
                return &other!=&b && overlaps(place,other.bounds);
            });
            if (!taken) return placeTarget(p,i,source,index);
        }
        return {};
    }
    // The place of a group under the pointer. On a tile, the lifted one comes before or after
    // it and the rest shifts, as it always did. On an empty place it simply lands there.
    // The pointer gives the place of the lifted tile, its top left one when it spans several: a
    // wide tile stays far enough from the right edge. The place is vacant when no other tile
    // reaches into what the lifted one would cover there.
    Target placeTarget(const PointF& p,int g,int source,int index) const {
        const auto& b=blocks[g];
        const PointF local{p.X-b.bounds.X,std::max(0.f,p.Y-b.bounds.Y-56)};
        const bool known=source>=0 && source<static_cast<int>(blocks.size()) && index>=0 && index<blocks[source].count;
        const Span size=known?blocks[source].spans[index]:Span{};
        const int under=static_cast<int>(local.Y/step)*across+std::clamp(static_cast<int>(local.X/step),0,across-size.across);
        const int own=source==g && index>=0 && index<b.count?b.places[index]:-1;
        Target result{g,index};
        if (under==own) return result;
        result.vacant=true;
        for (int i=0;i<b.count && result.vacant;++i)
            result.vacant=(source==g && i==index) || !overlap(under,size,b.places[i],b.spans[i],across);
        result.slot=result.vacant?under:insertion(local,across,step,own);
        result.before=static_cast<int>(std::count_if(b.places.begin(),b.places.end(),
            [&result](int place) {return place<result.slot;}));
        return result;
    }

    // The middle of a tile makes a folder, its border keeps the insertion.
    int mergeTarget(const PointF& p,int g,int source,int index) const {
        for (int i=0;i<blocks[g].count;++i) {
            if (g==source && i==index) continue;
            const auto r=tile(g,i);
            if (std::abs(p.X-r.X-r.Width*.5f)<step*.25f && std::abs(p.Y-r.Y-r.Height*.5f)<step*.3f) return i;
        }
        return -1;
    }

    Target target(const PointF& p,bool heading,int source=-1,int index=-1,bool merge=false) const {
        if (p.X<(heading?50.f:left-4) || p.Y<12.f || blocks.empty()) return {};
        if (!heading) {
            auto occupied=tileTarget(p,source,index);
            if (occupied.destination>=0) {
                if (merge) occupied.onto=mergeTarget(p,occupied.destination,source,index);
                if (occupied.onto>=0) occupied.before=occupied.onto;
                return occupied;
            }
        }
        const auto margin=heading?(pitch-span)*.5f:4.f;
        const auto col=std::clamp(static_cast<int>((p.X-left+margin)/pitch),0,reachable-1);
        if (p.X>right || (!heading && !anchored && !inFolder && p.X>left+static_cast<float>(col)*pitch+span+margin)) return {};
        const auto shape=heading && source>=0?blocks[source].bounds:RectF(0,0,step-4,slotHeight()-spacingY);
        const PointF origin{p.X-(heading?25.f:(step-4)*.5f),p.Y-(heading?25.f:56.f+(step-4)*.5f)};
        const auto place=snap(origin,shape,heading?source:-1);
        int i=0;
        for (const auto& b:blocks) {
            if (b.column>col) break;
            if (b.column==col && !(heading && i==source)) {
                if (p.Y<b.bounds.Y) break;
                if (heading && p.Y<b.bounds.GetBottom()) {
                    const bool down=source>=0 && col==blocks[source].column && i>source;
                    if (down || p.Y>=b.bounds.Y+b.bounds.Height*.5f) ++i;
                    break;
                }
            }
            ++i;
        }
        return {col,i,!heading,place.headers,place};
    }

    // Freeze the visible legacy positions once. Keep independent anchors when
    // screens get narrower; only a real displacement replaces an anchor.
    void remember(vector<Group>& groups) const {
        for (size_t j=0;j<groups.size();++j) {
            if (groups[j].position.cell<0) groups[j].position=blocks[j].place;
            groups[j].column=blocks[j].savedColumn;
        }
    }
    void displace(vector<Group>& groups,int priority) const {
        Board arranged(*this);
        arranged.arrange(groups,priority);
        for (size_t j=0;j<groups.size();++j) {
            const auto& b=arranged.blocks[j];
            if (!b.shifted && static_cast<int>(j)!=priority) continue;
            const bool unchanged=std::any_of(blocks.begin(),blocks.end(),[&](const Block& old) {
                return old.preferred==groups[j].position && old.place==b.place;
            });
            if (!unchanged) groups[j].position=b.place;
        }
    }
    Tile lift(vector<Tile>& tiles,int index) const {
        const auto from=cell(wrap(tiles,across),index);
        auto lines=split(std::move(tiles),across);
        auto lifted=pull(lines,from);
        tiles=join(std::move(lines),across);
        return lifted;
    }
    // Moves a tile to a row of a folder group. A full row passes its last tile
    // on to the next one. Returns false when nothing changes.
    bool insertInRow(vector<Group>& groups,int group,int index,const Target& to) const {
        auto& source=groups[group].tiles;
        const bool within=group==to.destination;
        vector<std::pair<wstring,bool>> before;
        if (within) for (const auto& item:source) before.emplace_back(item.app.id,item.newRow);
        const auto from=cell(blocks[group].lines,index);
        auto lines=split(std::move(groups[to.destination].tiles),across);
        Tile lifted;
        int column=to.before;
        if (within) {
            lifted=pull(lines,from);
            if (to.row==from.row && column>from.column) --column;
        } else lifted=lift(source,index);
        if (to.fresh) lines.insert(lines.begin()+to.row,vector<Tile>{});
        lines[to.row].insert(lines[to.row].begin()+(to.fresh?0:column),std::move(lifted));
        for (size_t row=to.row;row<lines.size() && overfull(lines,row,across);++row)
            do {
                if (row+1==lines.size()) lines.emplace_back();
                lines[row+1].insert(lines[row+1].begin(),std::move(lines[row].back()));
                lines[row].pop_back();
            } while (overfull(lines,row,across));
        auto& tiles=groups[to.destination].tiles;
        tiles=join(std::move(lines),across);
        return !within || !std::equal(tiles.begin(),tiles.end(),before.begin(),before.end(),
            [](const Tile& item,const auto& old){return item.app.id==old.first && item.newRow==old.second;});
    }
    // Moves a tile of the menu to a place of a group. On a vacant place nothing else moves and
    // the place left stays empty. Otherwise the tile is taken out and inserted: the tiles in
    // between shift by one place, as they always did, and the empty places stay among them.
    // Returns false when nothing changes.
    bool reseat(vector<Group>& groups,int group,int index,const Target& to) const {
        const bool within=group==to.destination;
        if (to.destination>=static_cast<int>(groups.size()) || index>=static_cast<int>(groups[group].tiles.size())) return false;
        auto& source=groups[group].tiles;
        auto& target=groups[to.destination].tiles;
        auto from=places(source,across);
        auto into=within?from:places(target,across);
        const int old=from[index];
        int slot=to.slot;
        if (slot<0) { // Only an index was given: the place of that tile, or the one after the last.
            const auto before=static_cast<size_t>(std::max(0,to.before));
            slot=before<into.size()?into[before]:into.empty()?0:into.back()+1;
        }
        if (within) {
            if (to.vacant) from[index]=slot;
            else {
                for (auto& place:from) if (place>old) --place;
                if (slot>old) --slot;
                for (auto& place:from) if (&place!=&from[index] && place>=slot) ++place;
                from[index]=slot;
            }
            if (from==into) return false;
            seat(source,from);
        } else {
            if (!to.vacant) {
                for (auto& place:from) if (place>old) --place;
                for (auto& place:into) if (place>=slot) ++place;
            }
            target.push_back(std::move(source[index]));
            into.push_back(slot);
            source.erase(source.begin()+index);
            from.erase(from.begin()+index);
            seat(source,from);
            seat(target,into);
        }
        // Rows left empty close: store what is shown.
        for (auto* tiles:{&source,&target}) seat(*tiles,places(*tiles,across));
        return true;
    }
    // Takes in a tile that no group has yet, where one dropped at this point would go. Returns
    // false, and changes nothing, where none can be dropped.
    bool receive(Layout& draft,const Tile& tile,const PointF& p) const {
        // The tile comes from a group of its own, out of the reach of every other. This group
        // counts one more tile, or the others would no longer arrange themselves.
        Block outside;
        outside.count=2;
        outside.places={0};
        outside.spans={spanOf(tile,across)};
        outside.lines=outside.reach={outside.spans[0].across};
        outside.column=outside.savedColumn=farthest;
        outside.place.rows=1'000'000;
        auto board=*this;
        board.update(outside);
        board.blocks.push_back(outside);
        const int source=static_cast<int>(blocks.size());
        auto next=draft;
        next.groups.push_back({{},{tile}});
        if (!board.project(next,source,0,board.target(p,false,source,0))) return false;
        draft=std::move(next);
        return true;
    }
    bool project(Layout& draft,int group,int index,const Target& dest) const {
        if (dest.destination<0 || group<0 || group>=static_cast<int>(blocks.size())) return false;
        int before=dest.before;
        auto& groups=draft.groups;
        if (index>=0 && !dest.createGroup) {
            const bool fixed=anchored || blocks[group].count==1 || groups[group].column>=0;
            if (dest.onto>=0) {
                if (fixed) remember(groups);
                draft.merge(group,index,dest.destination,dest.onto);
                return true;
            }
            if (!inFolder && !reseat(groups,group,index,dest)) return false;
            if (fixed) remember(groups);
            const int removed=group<dest.destination && blocks[group].count==1?1:0;
            if (!inFolder) draft.eraseEmptyGroup(group);
            else {
                if (!insertInRow(groups,group,index,dest)) return false;
                draft.eraseEmptyGroup(group);
            }
            if (fixed) displace(groups,dest.destination-removed);
            return true;
        }
        if (before<0 || before>static_cast<int>(blocks.size()) || (dest.createGroup && index<0)) return false;
        if (!dest.createGroup && before>group) --before;
        if (!dest.createGroup && blocks[group].place==dest.place) return false;
        remember(groups);
        Group moved;
        if (dest.createGroup) {
            moved.name=L"New group";
            for (int n=2;draft.index(moved.name)>=0;++n) moved.name=L"New group "+std::to_wstring(n);
        } else {
            moved=std::move(groups[group]);
            groups.erase(groups.begin()+group);
        }
        moved.column=before?std::max(dest.destination,groups[before-1].column):dest.destination;
        moved.position=dest.place;
        moved.gap=0;
        groups.insert(groups.begin()+before,std::move(moved));
        if (dest.createGroup) {
            const int source=group+(before<=group?1:0);
            if (inFolder) {
                groups[before].tiles.push_back(lift(groups[source].tiles,index));
                draft.eraseEmptyGroup(source);
            } else draft.move(source,index,before,0);
            if (group<before && blocks[group].count==1) --before;
        }
        for (size_t j=0;j<groups.size();++j)
            groups[j].columnBreak=j>0 && groups[j].column!=groups[j-1].column;
        displace(groups,before);
        return true;
    }
};

// The application enforces unique group names and unique application IDs.
// These keys remain stable when indices change, even across a row boundary.
struct Positions {
    using Map=std::map<wstring,RectF>;
    Map headings,tiles;
    Positions()=default;
    Positions(const vector<Group>& groups,const Board& board) {
        for (int i=0;i<static_cast<int>(groups.size());++i) {
            const auto& g=groups[i];
            headings.emplace(g.name,board.blocks[i].bounds);
            for (int j=0;j<static_cast<int>(g.tiles.size());++j)
                tiles.emplace(g.tiles[j].app.id,board.tile(i,j));
        }
    }
    RectF& lookup(const Group& group,int index) {
        return index<0?headings.at(group.name):tiles.at(group.tiles[index].app.id);
    }
    const RectF* find(const Group& group,int index) const {
        const auto& map=index<0?headings:tiles;
        const auto found=map.find(index<0?group.name:group.tiles[index].app.id);
        return found==map.end()?nullptr:&found->second;
    }
    static RectF blend(RectF r,const RectF& end,float progress) {
        const float f=progress*progress*(3.f-2.f*progress);
        r.X+=(end.X-r.X)*f;
        r.Y+=(end.Y-r.Y)*f;
        r.Width+=(end.Width-r.Width)*f;
        r.Height+=(end.Height-r.Height)*f;
        return r;
    }
    void advance(const Positions& end,float progress) {
        // A last-tile move can hide the source heading in the projection, and
        // a folder replaces the tiles that it has received.
        // Keep its old position so it can return on retarget or Escape.
        for (auto& [name,r]:headings) {
            auto next=end.headings.find(name);
            if (next!=end.headings.end()) r=blend(r,next->second,progress);
        }
        for (auto& [id,r]:tiles) {
            auto next=end.tiles.find(id);
            if (next!=end.tiles.end()) r=blend(r,next->second,progress);
        }
    }
};
}
