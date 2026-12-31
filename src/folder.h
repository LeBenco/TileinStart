#pragma once
#include "reorder.h"

namespace tis {
inline vector<Group> folderGroups(const Tile& folder) {
    vector<Group> groups;
    if (folder.sections.empty()) {
        groups.push_back({{},folder.children});
        return groups;
    }
    auto next=folder.children.begin();
    for (const auto& section:folder.sections) {
        groups.push_back({section.name,{next,next+section.count}});
        groups.back().position=section.position;
        next+=section.count;
    }
    return groups;
}
// Shared empty space above and to the left is removed.
inline void storeGroups(Tile& folder,vector<Group> groups) {
    auto first=groups.front().position;
    for (const auto& group:groups) {
        first.cell=std::min(first.cell,group.position.cell);
        first.rows=std::min(first.rows,group.position.rows);
        first.gutters=std::min(first.gutters,group.position.gutters);
        first.headers=std::min(first.headers,group.position.headers);
    }
    folder.children.clear();
    folder.sections.clear();
    for (auto& group:groups) {
        const auto& p=group.position;
        folder.sections.push_back({std::move(group.name),static_cast<int>(group.tiles.size()),
            {p.cell-first.cell,p.rows-first.rows,p.gutters-first.gutters,p.headers-first.headers}});
        folder.children.insert(folder.children.end(),std::make_move_iterator(group.tiles.begin()),
                               std::make_move_iterator(group.tiles.end()));
    }
    folder.tidy();
}
// An open folder arranges its groups with the same board as the menu. Its card
// is centred on the folder tile, in logical pixels, and moves only as far as
// needed to stay in the menu. Tiles shrink so that everything fits without
// scrolling. Only a huge folder then gets longer rows.
struct FolderGrid {
    static constexpr float padding=22.f,edge=12.f,sidebar=58.f,header=56.f;
    vector<Group> groups;
    int count=0;
    bool titled; // Leaves room for the titles.
    reorder::Board board;
    Gdiplus::PointF shift{}; // From the board to the menu.
    Gdiplus::RectF card{};
    Gdiplus::PointF origin{}; // Centre of the animation, always inside the card.

    // During a gesture, the held grid keeps its corner and gains some free space.
    FolderGrid(vector<Group> list,const reorder::Board& menu,const Gdiplus::PointF& icon,
               const FolderGrid* held=nullptr,const Gdiplus::SizeF& extra={})
        : groups(std::move(list)),titled(held || groups.size()>1 || !untitled(groups.front().name)),
          board(groups,held?held->board.across:menu.across,held?held->board.step:menu.step,
                {menu.viewport.Width-160,menu.viewport.Height-80}) {
        for (const auto& group:groups) count+=static_cast<int>(group.tiles.size());
        const auto room=board.viewport;
        auto area=content();
        while (board.step>24 && (area.Width+extra.Width>room.Width || area.Height+extra.Height>room.Height || crowded())) {
            int across=board.across;
            float step=board.step;
            if (groups.size()==1 && step<=48 && across<count && static_cast<float>(across+1)*step<=room.Width) ++across;
            else step-=2;
            board=reorder::Board(groups,across,step,room);
            area=content();
        }
        const float w=area.Width+extra.Width+2*padding,h=area.Height+extra.Height+2*padding;
        float x=icon.X-w/2,y=icon.Y-h/2;
        if (held) {
            const auto old=held->content();
            x=held->shift.X+old.X-padding;
            y=held->shift.Y+old.Y-padding-(held->titled?0:header);
        }
        card={std::round(std::clamp(x,sidebar,std::max(sidebar,menu.viewport.Width-edge-w))),
              std::round(std::clamp(y,edge,std::max(edge,menu.viewport.Height-edge-h))),w,h};
        shift={card.X+padding-area.X,card.Y+padding-area.Y};
        // The first, smallest frame must not leave the repainted card.
        x=card.X+w/2;
        y=card.Y+h/2;
        origin={std::clamp(icon.X,x-w*.42f,x+w*.42f),std::clamp(icon.Y,y-h*.42f,y+h*.42f)};
    }
    // A proposal during a gesture. Nothing moves under the pointer.
    FolderGrid(const FolderGrid& still,vector<Group> list) : FolderGrid(still) {
        groups=std::move(list);
        board.arrange(groups,-1);
        auto area=content();
        area.Offset(shift);
        area.Inflate(padding,padding);
        RectF::Union(card,card,area);
    }
    // A saved position does not fit at this tile size.
    bool crowded() const {
        return std::any_of(board.blocks.begin(),board.blocks.end(),[this](const reorder::Block& b) {
            return board.horizontal(b.preferred)+b.bounds.Width>board.right;
        });
    }
    RectF content() const {
        auto area=board.blocks.front().bounds;
        for (const auto& b:board.blocks) RectF::Union(area,area,b.bounds);
        if (!titled) {
            area.Y+=header;
            area.Height-=header;
        }
        return area;
    }
    bool shows(int group) const {return groups.size()>1 || !untitled(groups[group].name);}
    // Group and index of a tile counted from the start of the folder.
    std::pair<int,int> locate(int i) const {
        int group=0;
        while (i>=board.blocks[group].count) i-=board.blocks[group++].count;
        return {group,i};
    }
    RectF tile(int group,int i) const {
        auto r=board.tile(group,i);
        r.Offset(shift);
        return r;
    }
    RectF tile(int i) const {
        const auto [group,index]=locate(i);
        return tile(group,index);
    }
    RectF heading(int group) const {
        auto r=board.blocks[group].bounds;
        r.Offset(shift);
        r.Height=50;
        return r;
    }
    int at(const Gdiplus::PointF& p) const {
        for (int i=0;i<count;++i) if (tile(i).Contains(p)) return i;
        return -1;
    }
    int headingAt(const Gdiplus::PointF& p) const {
        for (int i=0;i<static_cast<int>(groups.size());++i) if (shows(i) && heading(i).Contains(p)) return i;
        return -1;
    }
    // The nearest tile above or below, or the same one.
    int vertical(int from,float direction) const {
        const auto r=tile(from);
        int best=from;
        float shortest=0;
        for (int i=0;i<count;++i) {
            const auto other=tile(i);
            const float y=(other.Y-r.Y)*direction,distance=y+2*std::abs(other.X-r.X);
            if (y<board.step*.5f || (best!=from && distance>=shortest)) continue;
            best=i;
            shortest=distance;
        }
        return best;
    }
    int above(int i) const {return vertical(i,-1);}
    int below(int i) const {return vertical(i,1);}
    reorder::Target target(const Gdiplus::PointF& p,bool title,int group,int index) const {
        const float left=title?50.f:board.left;
        return board.target({std::clamp(p.X-shift.X,left,board.right),std::max(12.f,p.Y-shift.Y)},title,group,index);
    }
    // The groups in reading order, at the place where they are shown.
    vector<Group> ordered() const {
        vector<int> order(groups.size());
        std::iota(order.begin(),order.end(),0);
        std::stable_sort(order.begin(),order.end(),[this](int a,int b) {
            const auto& first=board.blocks[a].bounds;
            const auto& second=board.blocks[b].bounds;
            return first.Y==second.Y?first.X<second.X:first.Y<second.Y;
        });
        vector<Group> result;
        for (const int i:order) {
            result.push_back({groups[i].name,groups[i].tiles});
            result.back().position=board.blocks[i].place;
        }
        return result;
    }
};
}
