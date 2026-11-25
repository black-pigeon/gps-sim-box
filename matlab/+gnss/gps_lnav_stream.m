function stream=gps_lnav_stream(e,t,options,previous,pages4,pages5,first_page,count)
%GPS_LNAV_STREAM Bounded navigation frames with an explicit 25-page phase.
% Page banks are 25-cell arrays; all bodies must be supplied by the caller.
first_page=double(lnav_uint(first_page,5,'first_page'));
count=double(lnav_uint(count,8,'count'));
if first_page<1 || first_page>25 || count<1 || count>240
    error('gnss:LnavStream','Expected first page 1..25 and 1..240 frames');
end
if ~iscell(pages4) || ~iscell(pages5) || numel(pages4)~=25 || numel(pages5)~=25
    error('gnss:LnavStream','Expected complete explicit 25-page banks');
end
for k=1:25
    pages4{k}=lnav_page_record(pages4{k},4);pages5{k}=lnav_page_record(pages5{k},5);
    if pages4{k}.page~=k || pages5{k}.page~=k
        error('gnss:LnavStream','Page-bank index must match its page number');
    end
end
t=gnss.gps_time(t.week,t.tow);
words=zeros(count*5,10,'uint32');
pages=mod(first_page-1+(0:count-1),25)+1;
state=previous;
for k=1:count
    start=gnss.gps_time(t.week,t.tow+(k-1)*30);
    [words((k-1)*5+(1:5),:),state]=gnss.gps_lnav_frame( ...
        e,start,options,state,pages4{pages(k)},pages5{pages(k)});
end
bits=gnss.gps_lnav_serialize(words);
stream=struct('schema',1,'start_time',t,'end_time',gnss.gps_time(t.week,t.tow+30*count), ...
    'frames',count,'pages',pages,'words',words,'bits',bits, ...
    'signs',int8(1-2*double(bits)),'next',state);
end
