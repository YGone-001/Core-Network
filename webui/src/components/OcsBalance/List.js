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

  .balance-enter {
    animation: ${transitions.stretchOut} .3s ease-in;
    animation-fill-mode: forwards;
  }

  .balance-leave {
    animation: ${transitions.shrinkIn} .15s ease-in;
    animation-fill-mode: forwards;
  }
`

const propTypes = {
  balances: PropTypes.arrayOf(PropTypes.object),
  onView: PropTypes.func,
  onEdit: PropTypes.func,
  onDelete: PropTypes.func,
  search: PropTypes.string
}

const List = ({ balances, deletedImsi, onView, onEdit, onDelete, search }) => {
  function pred(b){
    if (b.imsi.indexOf(search) !== -1){
      return true;
    }
  }
  const balanceList = balances
    .filter(pred)
    .sort(
      (a,b) => {
        if(a.imsi > b.imsi) return 1;
        if (a.imsi < b.imsi) return -1;
        return 0;
      }
    )
    .map(balance =>
      <Item
        key={balance.imsi}
        balance={balance}
        disabled={deletedImsi === balance.imsi}
        onView={onView}
        onEdit={onEdit}
        onDelete={onDelete} />
    );

  return (
    <Wrapper>
      <CSSTransitionGroup
        transitionName="balance"
        transitionEnterTimeout={300}
        transitionLeaveTimeout={150}>
        {balanceList}
      </CSSTransitionGroup>
    </Wrapper>
  )
}

List.propTypes = propTypes;

export default List;
