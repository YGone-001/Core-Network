import PropTypes from 'prop-types';

import styled from 'styled-components';
import oc from 'open-color';
import { media, transitions } from 'helpers/style-utils';
import CSSTransitionGroup from 'react-transition-group/CSSTransitionGroup';

import { Layout, Blank } from 'components';
import Item from './Item';

const Wrapper = styled.div`
  display: block;
  margin: 1rem 0.5rem;
  padding-bottom: 4rem;

  ${media.mobile`
    margin: 0.5rem 0.25rem;
  `}

  .subscriber-enter {
    animation: ${transitions.stretchOut} .3s ease-in;
    animation-fill-mode: forwards;
  }

  .subscriber-leave {
    animation: ${transitions.shrinkIn} .15s ease-in;
    animation-fill-mode: forwards;
  }
`

const EmptyMessage = styled.div`
  text-align: center;
  padding: 3rem;
  color: ${oc.gray[5]};
  font-size: 1.1rem;
`

const propTypes = {
  subscribers: PropTypes.arrayOf(PropTypes.object),
  onView: PropTypes.func,
  onEdit: PropTypes.func,
  onDelete: PropTypes.func,
  search: PropTypes.string,
  status: PropTypes.string
}

const List = ({ subscribers, deletedImsi, onView, onEdit, onDelete, search, status }) => {
  function pred(s){
    // Filter by IMSI or MSISDN
    const matchesSearch = !search ||
      (s.imsi && s.imsi.indexOf(search) !== -1) ||
      (s.msisdn && s.msisdn.indexOf(search) !== -1);

    // Filter by status
    const matchesStatus = !status || status === 'all' ||
      (s.status || 'active') === status;

    return matchesSearch && matchesStatus;
  }

  const hasFilter = search || (status && status !== 'all');
  const filteredList = subscribers.filter(pred);

  const subscriberList = filteredList
    .sort(
      (a,b) => {
        if(a.imsi > b.imsi) return 1;
        if (a.imsi < b.imsi) return -1;
        return 0;
      }
    )
    .map(subscriber =>
      <Item
        key={subscriber.imsi}
        subscriber={subscriber}
        disabled={deletedImsi === subscriber.imsi}
        onView={onView}
        onEdit={onEdit}
        onDelete={onDelete} />
    );

  if (hasFilter && filteredList.length === 0) {
    return (
      <Wrapper>
        <EmptyMessage>
          No subscribers found matching your search criteria
        </EmptyMessage>
      </Wrapper>
    );
  }

  return (
    <Wrapper>
      <CSSTransitionGroup
        transitionName="subscriber"
        transitionEnterTimeout={300}
        transitionLeaveTimeout={150}>
        {subscriberList}
      </CSSTransitionGroup>
    </Wrapper>
  )
}

List.propTypes = propTypes;

export default List;
